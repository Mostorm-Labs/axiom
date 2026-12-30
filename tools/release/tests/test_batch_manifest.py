import copy
import hashlib
import io
import unittest
import zipfile

from tools.release import batch_manifest as manifest
from tools.release.tests import test_parallel_policy as _fixture_test_parallel_policy


class BatchManifest(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_parallel_policy.ParallelPolicy()
        fixture.setUp()
        self.identity = fixture.identity
        self.digests = {'sdk.zip': 'a'*64, 'demo.zip': 'b'*64}
        self.data = manifest.contents(self.identity, self.digests, set(self.digests))
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, 'w') as archive:
            archive.writestr(manifest.NAME, self.data)
        self.archive = buf.getvalue()
        digest = 'sha256:' + hashlib.sha256(self.archive).hexdigest()
        self.artifact = dict(id=7, name=manifest.artifact_name(1), expired=False, digest=digest,
                             workflow_run=dict(id=42, head_sha=self.identity['sha'], repository_id=1306396623,
                                               head_repository_id=1306396623))
        self.receipt = dict(name=manifest.artifact_name(1), artifact_id=7, run_id=42, attempt=1,
                            revision=self.identity['sha'], version=self.identity['version'], digest=digest)
        self.job = dict(name='sdk / verify-release', run_id=42, run_attempt=1, head_sha=self.identity['sha'],
                        status='completed', conclusion='success', runner_id=20,
                        steps=[dict(name=name, status='completed', conclusion='success')
                               for name in (manifest.WRITE_STEP, manifest.UPLOAD_STEP)])
        self.args = dict(identity=self.identity, digests=self.digests, expected=set(self.digests), job=self.job,
                         artifact=self.artifact, receipt=self.receipt, download=lambda _: self.archive,
                         release_asset=self.data)

    def test_same_verified_batch(self):
        result = manifest.verify(**self.args)
        self.assertEqual(result['run'], 42)
        self.assertEqual(result['build'], 250)

    def test_later_attempt_manifest_cannot_reuse_previous_artifact(self):
        identity = self.identity | {'attempt': 2}
        data = manifest.contents(identity, self.digests, set(self.digests))
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, 'w') as archive:
            archive.writestr(manifest.NAME, data)
        blob = buf.getvalue()
        digest = 'sha256:' + hashlib.sha256(blob).hexdigest()
        job = self.job | {'run_attempt': 2}
        artifact = self.artifact | {'name':manifest.artifact_name(2), 'digest':digest}
        receipt = self.receipt | {'name':manifest.artifact_name(2), 'attempt':2, 'digest':digest}
        args = self.args | {'identity':identity, 'job':job, 'artifact':artifact, 'receipt':receipt,
                            'download':lambda _:blob, 'release_asset':data}
        self.assertEqual(manifest.verify(**args)['attempt'], 2)
        with self.assertRaises(ValueError):
            manifest.verify(**(args | {'artifact':artifact | {'name':manifest.artifact_name(1)}}))

    def test_write_requires_exact_unchanged_assets_and_never_overwrites(self):
        import tempfile
        from pathlib import Path
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            payload = {'sdk.zip':b'sdk', 'demo.zip':b'demo'}
            digests = {name:hashlib.sha256(data).hexdigest() for name,data in payload.items()}
            for name, data in payload.items():
                (root/name).write_bytes(data)
            output = root/'batch.json'
            data = manifest.write_verified(root, output, identity=self.identity,
                                           digests=digests, expected=set(digests))
            self.assertEqual(output.read_bytes(), data)
            with self.assertRaises(ValueError):
                manifest.write_verified(root, output, identity=self.identity,
                                        digests=digests, expected=set(digests))
            output.unlink()
            (root/'sdk.zip').write_bytes(b'changed')
            with self.assertRaises(ValueError):
                manifest.write_verified(root, output, identity=self.identity,
                                        digests=digests, expected=set(digests))
            self.assertFalse(output.exists())

    def test_untrusted_manifest_source_and_release_content_rejected(self):
        for change in ({'release_asset': b'forged'}, {'download': lambda _: b'forged'},
                       {'job': self.job | {'run_id': 43}}, {'job': self.job | {'run_attempt': 2}},
                       {'job': self.job | {'conclusion': 'failure'}},
                       {'artifact': self.artifact | {'expired': True}},
                       {'receipt': self.receipt | {'run_id': 43}},
                       {'digests': self.digests | {'sdk.zip': 'f'*64}}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                manifest.verify(**(self.args | change))
        job = copy.deepcopy(self.job)
        job['steps'][1]['conclusion'] = 'failure'
        with self.assertRaises(ValueError):
            manifest.verify(**(self.args | {'job': job}))


if __name__ == '__main__':
    unittest.main()
