import copy
import unittest

from tools.release import upload_resume
from tools.release.tests import test_parallel_policy as _fixture_test_parallel_policy


class UploadResume(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_parallel_policy.ParallelPolicy()
        fixture.setUp()
        self.identity, self.facts = fixture.identity, fixture.facts
        self.digests = {'sdk.zip': 'a'*64, 'demo.zip': 'b'*64}
        self.release = {'tag_name': 'v3.1.0', 'draft': True, 'asset_count': 1,
                        'batch': {key:self.identity[key] for key in ('run','attempt','sha','ref','build')}}
        self.assets = [{'name': 'sdk.zip', 'state': 'uploaded', 'digest': 'sha256:' + 'a'*64}]
        self.args = dict(identity=self.identity, facts=self.facts, digests=self.digests,
                         expected=set(self.digests), release=self.release, assets=self.assets,
                         tag_sha=self.identity['sha'])

    def test_only_missing_bytes_of_same_verified_batch_are_offered(self):
        self.assertEqual(upload_resume.plan(**self.args), ['demo.zip'])
        release = self.release | {'draft': False, 'asset_count': 2}
        assets = self.assets + [{'name': 'demo.zip', 'state': 'uploaded', 'digest': 'sha256:' + 'b'*64}]
        self.assertEqual(upload_resume.plan(**(self.args | {'release': release, 'assets': assets})), [])

    def test_changed_published_or_ambiguous_assets_never_overwritten(self):
        variants = [
            {'tag_sha': 'f'*40}, {'release': self.release | {'draft': False}},
            {'release': self.release | {'batch': self.release['batch'] | {'run': 99}}},
            {'release': self.release | {'batch': {}}},
            {'release': self.release | {'tag_name': 'v3.1.1'}},
            {'release': self.release | {'asset_count': 2}},
            {'assets': [{'name': 'sdk.zip', 'state': 'uploaded', 'digest': 'sha256:' + 'f'*64}]},
            {'assets': [{'name': 'sdk.zip', 'state': 'pending', 'digest': 'sha256:' + 'a'*64}]},
            {'assets': [{'name': 'other.zip', 'state': 'uploaded', 'digest': 'sha256:' + 'a'*64}]},
            {'assets': self.assets * 2, 'release': self.release | {'asset_count': 2}},
            {'digests': {'sdk.zip': 'a'*64}},
        ]
        for change in variants:
            with self.subTest(change=change), self.assertRaises(ValueError):
                upload_resume.plan(**(self.args | change))

    def test_cross_run_failure_cancellation_or_missing_evidence_rejected(self):
        for name in ('regression', 'g0', 'package_verification', 'windows_signed', 'apple_cleanup'):
            for field, value in [('run', 99), ('attempt', 2), ('build', 251), ('sha', 'f'*40),
                                 ('result', 'failure'), ('result', 'cancelled')]:
                facts = copy.deepcopy(self.facts)
                facts[name][field] = value
                with self.subTest(name=name, field=field, value=value), self.assertRaises(ValueError):
                    upload_resume.plan(**(self.args | {'facts': facts}))


class UploadTransport(unittest.TestCase):
    def setUp(self):
        import hashlib
        import tempfile
        from pathlib import Path
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        fixture = UploadResume()
        fixture.setUp()
        self.fixture = fixture
        self.contents = {'sdk.zip': b'sdk bytes', 'demo.zip': b'demo bytes'}
        self.digests = {name: hashlib.sha256(data).hexdigest() for name, data in self.contents.items()}
        for name, data in self.contents.items():
            (self.root/name).write_bytes(data)
        self.release = fixture.release | {'asset_count': 0}
        self.assets = []
        self.sent = []
        self.published = 0

    def read(self):
        return {'release': self.release | {'asset_count': len(self.assets)},
                'assets': copy.deepcopy(self.assets), 'tag_sha': self.fixture.identity['sha']}

    def upload(self, name, stream):
        data = stream.read()
        if name in {item['name'] for item in self.assets}:
            raise RuntimeError('must never replace')
        self.sent.append(name)
        self.assets.append({'name': name, 'state': 'uploaded', 'digest': 'sha256:' + self.digests[name]})
        self.assertEqual(data, self.contents[name])

    def publish(self):
        self.published += 1
        self.release['draft'] = False

    def execute(self, **change):
        f = self.fixture
        args = dict(directory=self.root, identity=f.identity, facts=f.facts, digests=self.digests,
                    expected=set(self.digests), read_state=self.read, upload=self.upload, publish=self.publish)
        return upload_resume.execute(**(args | change))

    def test_upload_readback_then_idempotent_complete(self):
        self.assertTrue(self.execute())
        self.assertEqual(self.sent, ['demo.zip', 'sdk.zip'])
        self.assertEqual(self.published, 1)
        self.assertTrue(self.execute())
        self.assertEqual(len(self.sent), 2)
        self.assertEqual(self.published, 1)

    def test_timeout_after_upload_uses_readback_without_replacing(self):
        def timeout(name, stream):
            self.upload(name, stream)
            raise TimeoutError('ambiguous response')
        self.assertTrue(self.execute(upload=timeout))
        self.assertEqual(len(self.sent), 2)

    def test_publish_timeout_requires_successful_complete_readback(self):
        def timed_out_after_publish():
            self.publish()
            raise TimeoutError('ambiguous response')
        self.assertTrue(self.execute(publish=timed_out_after_publish))
        self.assertEqual(self.published, 1)

    def test_failed_upload_or_changed_file_never_publishes(self):
        def fail(*_):
            raise TimeoutError('no upload')
        with self.assertRaises(TimeoutError):
            self.execute(upload=fail)
        self.assertEqual(self.published, 0)
        (self.root/'demo.zip').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'differs'):
            self.execute()
        self.assertEqual(self.published, 0)
        self.assertEqual(self.sent, [])

    def test_late_tag_drift_stops_before_publication(self):
        original = self.read
        def drift():
            state = original()
            if self.sent:
                state['tag_sha'] = 'f'*40
            return state
        with self.assertRaises(ValueError):
            self.execute(read_state=drift)
        self.assertEqual(self.published, 0)


if __name__ == '__main__':
    unittest.main()
