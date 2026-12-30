"""Synthetic release batch from restored bytes through idempotent readback."""
import copy
import hashlib
import io
from pathlib import Path
import tempfile
import unittest
import zipfile

from tools.release import auto_github, batch_manifest, github_draft, github_upload, package_inventory
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class AutoGitHub(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        server = self.root/'server'
        server.mkdir()
        self.world = InMemoryGitHub(server)
        self.world.present = False
        self.world.assets = []
        names = package_inventory.EXPECTED | {'SHA256SUMS','release.json'}
        self.files = {name:('synthetic verified '+name).encode() for name in names}
        self.world.files = self.files
        self.world.digests = {name:hashlib.sha256(data).hexdigest() for name,data in self.files.items()}
        self.world.manifest = batch_manifest.contents(self.world.identity, self.world.digests, names)
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, 'w') as zipped:
            zipped.writestr(batch_manifest.NAME, self.world.manifest)
        self.world.archive = archive.getvalue()
        self.world.artifact['digest'] = 'sha256:'+hashlib.sha256(self.world.archive).hexdigest()

    def publish(self, *, restore=None, facts=None, directory='out', api=None):
        world = self.world
        def restore_files(_, root):
            root.mkdir()
            for name, data in self.files.items():
                (root/name).write_bytes(data)
        return auto_github.publish(identity=world.identity, facts=world.facts if facts is None else facts,
            payload={'files':world.digests}, directory=self.root/directory, api=api or world.api,
            artifact_bytes=lambda _:world.archive, asset_bytes=lambda _:world.manifest,
            restore=restore or restore_files,
            create=github_draft.GitHubDraft('synthetic-token', connection=world.connect).create,
            transport=lambda release_id:github_upload.GitHubUpload(release_id, 'synthetic-token', connection=world.connect))

    def test_full_batch_and_idempotent_readback(self):
        self.assertEqual(self.publish(), 10)
        count = len(self.world.operations)
        self.assertFalse(self.world.draft)
        self.assertEqual(self.publish(directory='retry'), 10)
        self.assertEqual(len(self.world.operations), count)
        self.assertEqual(self.world.operations[0][1], 'POST')
        self.assertTrue(self.world.operations[1][2].endswith('?name='+batch_manifest.NAME))
        self.assertEqual(self.world.operations[-1][1], 'PATCH')

    def test_wrong_bytes_or_failed_regression_never_create_draft(self):
        def wrong(_, root):
            root.mkdir()
            for name, data in self.files.items():
                (root/name).write_bytes(data+b'tampered')
        with self.assertRaises(ValueError):
            self.publish(restore=wrong)
        self.assertEqual(self.world.operations, [])
        facts = copy.deepcopy(self.world.facts)
        facts['regression']['result'] = 'cancelled'
        with self.assertRaises(ValueError):
            self.publish(facts=facts, directory='retry')
        self.assertEqual(self.world.operations, [])

    def test_release_id_change_never_finalizes(self):
        original = self.world.api
        def drift(path):
            if path == 'releases/11/assets?per_page=100&page=1':
                return copy.deepcopy(self.world.assets)
            value = original(path)
            if path == 'releases?per_page=100&page=1' and self.world.operations and len(self.world.operations) > 1:
                value[0]['id'] = 11
            return value
        with self.assertRaises(ValueError):
            self.publish(api=drift)
        self.assertTrue(self.world.draft)
        self.assertNotIn('PATCH', [operation[1] for operation in self.world.operations])
