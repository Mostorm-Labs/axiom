import copy
import hashlib
import unittest

from tools.release import batch_manifest, recovery_state
from tools.release.tests.test_batch_manifest import BatchManifest
from tools.release.tests.test_parallel_policy import ParallelPolicy


class RecoveryState(unittest.TestCase):
    def setUp(self):
        batch = BatchManifest()
        batch.setUp()
        self.batch = batch
        f = ParallelPolicy()
        f.setUp()
        self.facts = f.facts
        ref_id = 'e'*40
        self.asset = dict(id=15, name=batch_manifest.NAME, state='uploaded', size=len(batch.data),
                          digest='sha256:' + hashlib.sha256(batch.data).hexdigest())
        self.paths = {
            'git/ref/tags/v3.1.0': {'object': {'type': 'tag', 'sha': ref_id}},
            'git/tags/'+ref_id: {'tag': 'v3.1.0', 'object': {'type': 'commit', 'sha': batch.identity['sha']}},
            'releases/tags/v3.1.0': {'id': 10, 'tag_name': 'v3.1.0', 'draft': True},
            'releases/10/assets?per_page=100&page=1': [self.asset],
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1':
                {'total_count': 1, 'jobs': [batch.job | {'id': 11}]},
            'actions/runs/42/artifacts?per_page=100&page=1':
                {'total_count': 1, 'artifacts': [{'id': 7, 'name': batch_manifest.NAME}]},
            'actions/artifacts/7': batch.artifact,
        }

    def read(self, **changes):
        b = self.batch
        args = dict(identity=b.identity, facts=self.facts, digests=b.digests, expected=set(b.digests),
                    api=lambda path: copy.deepcopy(self.paths[path]), artifact_bytes=lambda _: b.archive,
                    asset_bytes=lambda _: b.data)
        return recovery_state.collect(**(args | changes))

    def test_authenticated_same_batch(self):
        state = self.read()
        self.assertEqual(state['release']['batch']['run'], 42)
        self.assertEqual(state['digests'][batch_manifest.NAME], hashlib.sha256(self.batch.data).hexdigest())

    def test_foreign_moved_missing_or_incomplete_evidence_rejected(self):
        mutations = [
            ('git/ref/tags/v3.1.0', lambda x: x['object'].update(type='commit')),
            ('git/tags/'+'e'*40, lambda x: x['object'].update(sha='f'*40)),
            ('releases/10/assets?per_page=100&page=1', lambda x: x.clear()),
            ('releases/10/assets?per_page=100&page=1', lambda x: x[0].update(digest='sha256:'+'f'*64)),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda x: x.update(total_count=2)),
            ('actions/runs/42/artifacts?per_page=100&page=1', lambda x: x['artifacts'].append(x['artifacts'][0])),
            ('actions/artifacts/7', lambda x: x['workflow_run'].update(id=43)),
        ]
        for path, mutate in mutations:
            saved = copy.deepcopy(self.paths[path])
            mutate(self.paths[path])
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.read()
            self.paths[path] = saved
        for change in ({'artifact_bytes': lambda _: b'forged'}, {'asset_bytes': lambda _: b'forged'}):
            with self.assertRaises(ValueError):
                self.read(**change)


if __name__ == '__main__':
    unittest.main()
