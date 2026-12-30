import copy
import tempfile
from pathlib import Path
import unittest

from tools.release import protocol_packet
from tools.release.tests.test_release_recovery_e2e import InMemoryGitHub


class ProtocolPacketTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.world = InMemoryGitHub(Path(temp.name))
        job = next(item for item in self.world.fixture.jobs if item['name'] == 'sdk / protocol-candidate')
        self.job = copy.deepcopy(job)
        self.annotations = [{'message':'Verified protocol SHA256 ' + 'b'*64},
                            {'message':'Verified protocol packet 55:' + 'c'*64}]

    def collect(self, facts=None):
        def api(path):
            if path.endswith('/jobs?per_page=100&page=1'):
                return {'total_count':1, 'jobs':[copy.deepcopy(self.job)]}
            if path.endswith('/annotations?per_page=100'):
                return copy.deepcopy(self.annotations)
            raise ValueError('unexpected API path')
        return protocol_packet.collect(self.world.identity, self.world.facts if facts is None else facts, api=api)

    def test_exact_authenticated_producer_and_packet(self):
        self.assertEqual(self.collect(), ({'candidate.tgz':'b'*64}, '55:'+'c'*64))

    def test_missing_duplicate_or_cross_round_never_authorize(self):
        for change in ({'run_attempt':2}, {'head_sha':'d'*40}, {'conclusion':'failure'}, {'id':0}):
            old = self.job.copy()
            self.job.update(change)
            with self.subTest(change=change), self.assertRaises(ValueError): self.collect()
            self.job = old
        self.annotations.append(self.annotations[0])
        with self.assertRaises(ValueError): self.collect()
        facts = copy.deepcopy(self.world.facts)
        facts['regression']['result'] = 'cancelled'
        with self.assertRaises(ValueError): self.collect(facts)
