import copy
import unittest

from tools.release import upload_resume
from tools.release.tests.test_parallel_policy import ParallelPolicy


class UploadResume(unittest.TestCase):
    def setUp(self):
        fixture = ParallelPolicy()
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


if __name__ == '__main__':
    unittest.main()
