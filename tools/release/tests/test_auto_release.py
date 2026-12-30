import hashlib
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.release import (auto_github, auto_registry, auto_release, batch_manifest, github_draft,
                           github_upload, package_inventory, registry_preflight)
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class AutoReleaseTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        server = self.root/'server'
        server.mkdir()
        self.world = InMemoryGitHub(server)
        self.world.present, self.world.assets = False, []
        names = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
        self.files = {name:('verified '+name).encode() for name in names}
        self.world.files = self.files
        self.world.digests = {name:hashlib.sha256(data).hexdigest() for name, data in self.files.items()}
        self.world.manifest = batch_manifest.contents(self.world.identity, self.world.digests, names)
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, 'w') as archive:
            archive.writestr(batch_manifest.NAME, self.world.manifest)
        self.world.archive = stream.getvalue()
        self.world.artifact['digest'] = 'sha256:' + hashlib.sha256(self.world.archive).hexdigest()
        self.registry, self.events = {}, []

    def invoke(self, dirname, *, fail_protocol=False, facts=None, authenticate=None, move_tag=False):
        world = self.world
        root = self.root/dirname
        root.mkdir()
        def restore(_, directory):
            self.assertNotIn('NODE_AUTH_TOKEN', os.environ)
            directory.mkdir()
            for name, data in self.files.items():
                (directory/name).write_bytes(data)
        def prepare(*, identity, facts, delivery, payload, directory, api):
            self.assertNotIn('NODE_AUTH_TOKEN', os.environ)
            self.assertEqual(os.environ.get('GH_TOKEN'), 'gh-fixture')
            directory.mkdir()
            result = {}
            for name in (registry_preflight.WEB, registry_preflight.PROTOCOL):
                path = directory/(name.split('/')[-1]+'.tgz')
                path.write_bytes(name.encode())
                result[name] = {'path':path, 'version':identity['version'],
                                'sha256':hashlib.sha256(path.read_bytes()).hexdigest()}
            if move_tag:
                world.tag_sha = 'f'*40
            return result
        def registry(**kwargs):
            self.assertEqual(os.environ.get('NODE_AUTH_TOKEN'), 'npm-fixture')
            for name in ('GH_TOKEN', 'AXIOM_SEALED_IDENTITY', 'WECOM_ROBOTS_KEY'):
                self.assertNotIn(name, os.environ)
            def publish(path, version, tag, *, name, allow_first, recovery_tag, allow_newer_latest):
                if fail_protocol and name == registry_preflight.PROTOCOL:
                    raise RuntimeError('synthetic registry failure')
                digest = hashlib.sha256(path.read_bytes()).hexdigest()
                if name in self.registry and self.registry[name] != digest:
                    raise ValueError('different published bytes')
                result = 'already-published-identical' if name in self.registry else 'published-and-verified'
                self.registry[name] = digest
                self.events.append(('registry', name))
                return result
            def preflight(packages):
                return {name+'@'+version:('occupied' if name in self.registry else 'available')
                        for name, version in packages.items()}
            return auto_registry.deliver(**kwargs, publish=publish, preflight=preflight, readback=lambda *_a,**_k:None)
        def github(**kwargs):
            self.assertNotIn('NODE_AUTH_TOKEN', os.environ)
            self.assertEqual(os.environ.get('GH_TOKEN'), 'gh-fixture')
            self.assertEqual(set(self.registry), {registry_preflight.WEB, registry_preflight.PROTOCOL})
            self.events.append(('github', None))
            return auto_github.publish(**kwargs)
        def api(path):
            if path == 'branches/main': return {'commit':{'sha':world.identity['sha']}}
            return world.api(path)
        kwargs = dict(identity=world.identity, facts=world.facts if facts is None else facts,
            payload={'files':world.digests}, directory=root, api=api,
            artifact_bytes=lambda _:world.archive, asset_bytes=lambda _:world.manifest, restore=restore,
            create=github_draft.GitHubDraft('synthetic', connection=world.connect).create,
            transport=lambda release_id:github_upload.GitHubUpload(release_id,'synthetic',connection=world.connect),
            prepare=prepare, registry=registry, github_publish=github)
        if authenticate is not None:
            kwargs['authenticate'] = authenticate
        env = {'GH_TOKEN':'gh-fixture','NODE_AUTH_TOKEN':'npm-fixture',
               'AXIOM_SEALED_IDENTITY':'identity-fixture','WECOM_ROBOTS_KEY':'wecom-fixture'}
        with patch.dict(os.environ, env, clear=True):
            result = auto_release.deliver(**kwargs)
            self.assertEqual(os.environ['NODE_AUTH_TOKEN'], 'npm-fixture')
            return result

    def test_verified_registry_then_github_and_idempotent_retry(self):
        release_id, digest = self.invoke('first')
        self.assertEqual(release_id, 10)
        self.assertEqual(digest, hashlib.sha256(self.world.manifest).hexdigest())
        self.assertEqual(self.events[-1], ('github', None))
        count = len(self.world.operations)
        self.invoke('retry')
        self.assertEqual(len(self.world.operations), count)

    def test_partial_registry_then_same_batch_resume_without_early_github(self):
        with self.assertRaises(RuntimeError):
            self.invoke('first', fail_protocol=True)
        self.assertEqual(set(self.registry), {registry_preflight.WEB})
        self.assertEqual(self.world.operations, [])
        self.invoke('retry')
        self.assertEqual(set(self.registry), {registry_preflight.WEB, registry_preflight.PROTOCOL})
        self.assertEqual(self.world.operations[0][1], 'POST')

    def test_manifest_authentication_failure_never_writes(self):
        def reject(*_): raise ValueError('synthetic bad manifest')
        with self.assertRaises(ValueError): self.invoke('first', authenticate=reject)
        self.assertEqual(self.registry, {})
        self.assertEqual(self.world.operations, [])

    def test_foreign_existing_github_release_stops_before_registry(self):
        self.world.present = True
        original = self.world.api
        def foreign(path):
            result = original(path)
            if path == 'releases?per_page=100&page=1':
                result[0]['name'] = 'foreign release'
            return result
        self.world.api = foreign
        with self.assertRaises(ValueError): self.invoke('first')
        self.assertEqual(self.registry, {})
        self.assertEqual(self.world.operations, [])

    def test_tag_move_before_registry_never_writes(self):
        with self.assertRaises(ValueError): self.invoke('first', move_tag=True)
        self.assertEqual(self.registry, {})
        self.assertEqual(self.world.operations, [])

    def test_entry_rechecks_source_and_removes_staging(self):
        from tools.release import github_read, round_evidence, trusted_run
        output = self.root/'output'
        env = {'AXIOM_AUTO_PUBLISH':'true', 'GITHUB_JOB':'publish-auto', 'GH_TOKEN':'synthetic',
               'GITHUB_RUN_ID':'42', 'RUNNER_TEMP':str(self.root), 'DELIVERY_FILES':'{"files":{}}',
               'GITHUB_OUTPUT':str(output)}
        with patch.object(trusted_run, 'event_from_environment', return_value={'fixture':True}), \
                patch.object(trusted_run, 'admit') as admit, \
                patch.object(round_evidence, 'collect', return_value=(self.world.identity,self.world.facts)), \
                patch.object(github_read, 'GitHubRead'), \
                patch.object(auto_release, 'deliver', return_value=(10,'b'*64)):
            auto_release.main(env)
            self.assertEqual(admit.call_args.args[1], 'publisher')
            self.assertFalse((self.root/'axiom-publication-42').exists())
            self.assertEqual(output.read_text(), 'release_id=10\nmanifest_digest='+'b'*64+'\n')
