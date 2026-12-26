"""No network, no publication. Cover the Build 241 dispatch and reconciliation gates."""
import base64
import io
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.release import recover_241 as r


class Recovery(unittest.TestCase):
    def setUp(self):
        self.scope = dict(GITHUB_REPOSITORY=r.signed.REPO, GITHUB_REPOSITORY_ID=str(r.signed.RID),
                          GITHUB_REF=r.REF, GITHUB_REF_PROTECTED='true', GITHUB_SHA=r.SHA, GITHUB_RUN_ATTEMPT='1',
                          GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_ACTOR='luckievan',
                          GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_RUN_ID='51999999999',
                          GITHUB_WORKFLOW_REF=f'{r.signed.REPO}/{r.signed.ENTRY}@{r.REF}',
                          GITHUB_JOB='recover-241', RUNNER_ENVIRONMENT='github-hosted',
                          RUNNER_OS='Linux', RUNNER_ARCH='X64', CONTROL_SHA='f' * 40,
                          CONTROL_REF=r.signed.REPO+'/.github/workflows/sdk-execute.yml@refs/heads/main')
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.dest = Path(root.name)
        self.preflight = {n + '@' + r.VERSION: 'available' for n in r.RN}
        self.preflight[r.registry.WEB + '@' + r.VERSION] = 'occupied'
        self.preflight[r.FIRST] = 'first creation'
        self.state = {'files': {r.file_name(n): '1' * 64 for n in r.TARGETS}}

    def test_only_original_protected_tag_and_hosted_dispatch(self):
        with patch.object(r.registry, 'coordinates', return_value={n: r.VERSION for n in (r.registry.WEB, *r.TARGETS)}):
            r.scope(self.scope)
            for k, v in self.scope.items():
                bad = str(r.RUN) if k == 'GITHUB_RUN_ID' else 'changed'
                with self.subTest(k=k), self.assertRaises(ValueError):
                    r.scope({**self.scope, k: bad})
        with self.assertRaises(ValueError):
            r.check_pin(self.state)

    def test_recovery_does_not_replace_an_existing_coordinate(self):
        existing = {r.registry.WEB, r.RN[1]}
        def status(n, _):
            return 'identical' if n in existing else 'missing'
        with (patch.object(r, 'check_pin'), patch.object(r.registry, 'coordinates',
              return_value={n: r.VERSION for n in (r.registry.WEB, *r.TARGETS)}),
              patch.object(r.registry, 'check', return_value=self.preflight),
              patch.object(r, 'check_target', side_effect=status),
              patch.object(r, 'put_once', side_effect=lambda n, *_: existing.add(n)) as write):
            r.deliver(self.state, self.dest)
            r.deliver(self.state, self.dest)
            self.assertEqual([c.args[0] for c in write.call_args_list], [n for n in r.TARGETS if n != r.RN[1]])

    def test_late_conflict_prevents_first_put_and_an_uncertain_put_stops_batch(self):
        def status(n, _):
            if n == r.registry.PROTOCOL:
                raise ValueError('last coordinate conflicted')
            return 'identical' if n == r.registry.WEB else 'missing'
        with (patch.object(r, 'check_pin'), patch.object(r.registry, 'coordinates',
              return_value={n: r.VERSION for n in (r.registry.WEB, *r.TARGETS)}),
              patch.object(r.registry, 'check', return_value=self.preflight),
              patch.object(r, 'check_target', side_effect=status) as read,
              patch.object(r, 'put_once', side_effect=TimeoutError) as write):
            with self.assertRaises(ValueError):
                r.deliver(self.state, self.dest)
            write.assert_not_called()
            read.side_effect = lambda n, h: 'identical' if n == r.registry.WEB else 'missing'
            with self.assertRaises(TimeoutError):
                r.deliver(self.state, self.dest)
            self.assertEqual(write.call_count, 1)

    def test_unexpected_inputs_fail_before_write(self):
        with patch.object(r.subprocess, 'run') as run:
            for name in (r.registry.WEB, r.registry.MCP, 'external'):
                with self.assertRaises(ValueError):
                    r.put_once(name, self.dest, '1'*64)
            path = self.dest / r.file_name(r.RN[0])
            path.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                r.put_once(r.RN[0], path, '1'*64)
            run.assert_not_called()

    def test_protocol_sparse_checkout_and_recovery_are_scoped(self):
        yaml = (r.ROOT / '.github/workflows/sdk-execute.yml').read_text()
        protocol = yaml.split('\n  publish-protocol:\n')[1].split('\n  notify-wecom:')[0]
        self.assertEqual(protocol.count('sparse-checkout:'), 2)
        self.assertEqual(protocol.count('            schema/axiom/v1/proto\n'), 2)
        job = yaml.split('\n  recover-241:\n')[1]
        trigger = job.split('    if: ',1)[1].splitlines()[0]
        self.assertIn('if: '+chr(36)+'{{ !(' + trigger + ') }}', yaml.split('\n  credentials:\n')[1].split('\n  identity:')[0])
        for required in ('needs: source', 'ubuntu-24.04', 'environment: axiom-release-2108',
                         'github.ref_protected', 'github.run_attempt == 1',
                         'schema/axiom/v1/proto', 'protocol_package.py check', 'if: always()'):
            self.assertIn(required, job)
        self.assertNotIn('contents: write', job)
        self.assertNotIn('actions: write', job)
        self.assertNotIn('npm pack', job)
        steps = job.split('      - ')
        self.assertEqual(sum('NODE_AUTH_TOKEN:' in s for s in steps), 1)
        self.assertEqual(sum('AXIOM_SEALED_IDENTITY:' in s for s in steps), 1)
        for step in steps:
            if 'NODE_AUTH_TOKEN:' in step:
                self.assertNotIn('AXIOM_SEALED_IDENTITY:', step)
                self.assertNotIn('GH_TOKEN:', step)

    def test_original_named_packages_are_local_to_locked_npm(self):
        cli = shutil.which('npm')
        if not cli or not shutil.which('node'):
            self.skipTest('npm parser tested in Node-enabled release checks')
        if os.name == 'nt':
            cli = Path(cli).parent / 'node_modules/npm/bin/npm-cli.js'
        script = """
const npm = require('node:module').createRequire(process.argv[1])
const npa = npm('npm-package-arg')
const assert = require('node:assert/strict')
const path = require('node:path')
for (const f of process.argv.slice(2)) {
  const archive = path.resolve('release-assets',f)
  const got = npa(archive)
  assert.equal(got.type, 'file')
  assert.equal(got.fetchSpec, archive)
}
"""
        subprocess.run(['node','-e',script,Path(cli).resolve(),*(r.file_name(n) for n in r.RN)],check=True)

    def test_signed_authorization_binds_the_same_reviewed_controller_and_expires(self):
        key = self.dest / 'fixture'
        subprocess.run(['ssh-keygen', '-q', '-t', 'ed25519', '-N', '', '-f', key], check=True)
        signer = ' '.join(key.with_suffix('.pub').read_text().split()[:2])
        body = dict(pin=r.PIN, sha=r.SHA, control=self.scope['CONTROL_SHA'], issued=1000,
                    tested='a'*40, checks=10, private=self.state['files'])
        data = r.canonical(body)
        signature = subprocess.run(['ssh-keygen', '-Y', 'sign', '-f', key, '-n', r.DOMAIN],
                                   input=data, capture_output=True, check=True).stdout
        def approval(value):
            return r.SHA + ':' + r.DOMAIN + '.' + base64.b64encode(value).decode() + '.' + base64.b64encode(signature).decode()
        good = dict(**self.scope, TOOL_PIN=r.signed.tool_digest(), SIGNER=signer, RECOVERY_APPROVAL=approval(data))
        with patch.object(r.time, 'time', return_value=1001):
            self.assertEqual(r.approval(good), body)
            for key, value in [('TOOL_PIN', '0'*64), ('CONTROL_SHA', 'b'*40),
                               ('RECOVERY_APPROVAL', approval(r.canonical(dict(body, sha='1'*40))))]:
                with self.assertRaises((ValueError, subprocess.CalledProcessError)):
                    r.approval({**good, key: value})
        with patch.object(r.time, 'time', return_value=1001+r.signed.TTL), self.assertRaises(ValueError):
            r.approval(good)

    def test_reject_duplicate_or_wrong_invocation(self):
        actor = {'login': 'luckievan'}
        repo = {'id': r.signed.RID}
        run = dict(id=int(self.scope['GITHUB_RUN_ID']), status='in_progress', event='workflow_dispatch',
                   head_branch=r.TAG, head_sha=r.SHA, path=r.signed.ENTRY, run_attempt=1,
                   actor=actor, triggering_actor=actor, repository=repo, head_repository=repo)
        with patch.object(r, 'api', return_value={'total_count': 1, 'workflow_runs': [run]}) as api:
            r.unique_dispatch(self.scope)
            api.return_value['total_count'] = 2
            with self.assertRaises(ValueError):
                r.unique_dispatch(self.scope)
            api.return_value.update(total_count=1, workflow_runs=[dict(run, head_sha='a'*40)])
            with self.assertRaises(ValueError):
                r.unique_dispatch(self.scope)

    def test_both_metadata_views_and_authenticated_bytes_must_match(self):
        name = r.RN[0]
        payload = b'original'
        path = '/' + name.replace('/', '%2f')
        expected = r.hashlib.sha256(payload).hexdigest()
        dist = dict(tarball=f'{r.web_first.URL}/{name}/-/{name.split("/")[1]}-{r.VERSION}.tgz',
                    integrity='sha512-'+base64.b64encode(r.hashlib.sha512(payload).digest()).decode())
        entry = dict(name=name, version=r.VERSION, buildNumber=r.BUILD, dist=dist)
        meta = {'name': name, 'versions': {r.VERSION: entry}, 'dist-tags': {'latest': r.VERSION}}
        data = {path: (200, meta), path+'/'+r.VERSION: (200, entry)}
        with (patch.object(r.registry, 'get', side_effect=data.__getitem__),
              patch.dict(os.environ, {'NODE_AUTH_TOKEN': 'example-only'}),
              patch.object(r.http.client, 'HTTPSConnection') as connect):
            resp = connect.return_value.getresponse.return_value
            resp.status = 200
            resp.read.side_effect = io.BytesIO(payload).read
            self.assertEqual(r.check_target(name, expected), 'identical')
            connect.assert_called_once_with(r.web_first.HOST, timeout=90)
            for value in [dict(entry, buildNumber=1), dict(entry, dist=dict(dist, tarball='other'))]:
                data[path+'/'+r.VERSION] = (200, value)
                resp.read.side_effect = io.BytesIO(payload).read
                with self.assertRaises(ValueError):
                    r.check_target(name, expected)
            data[path+'/'+r.VERSION] = (200, entry)
            resp.read.side_effect = io.BytesIO(b'other').read
            with self.assertRaises(ValueError):
                r.check_target(name, expected)
            resp.status = 302
            with self.assertRaises(ValueError):
                r.check_target(name, expected)
