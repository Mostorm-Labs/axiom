import copy
import unittest

from tools.release import producer_evidence, round_evidence
from tools.release.tests.test_parallel_policy import ParallelPolicy
from tools.release.tests.test_producer_evidence import ProducerEvidence


class RoundEvidence(unittest.TestCase):
    def setUp(self):
        identity = ParallelPolicy()
        identity.setUp()
        self.identity = identity.identity
        producer = ProducerEvidence()
        producer.setUp()
        self.jobs = producer.jobs
        # Producer fixture is bound to the same run and SHA as the identity.
        for index, (name, labels) in enumerate(round_evidence.EXTRA.items(), 10):
            self.jobs.append(dict(id=index, name=name, run_id=42, run_attempt=1, head_sha='a'*40,
                                  status='completed', conclusion='success', runner_id=index,
                                  steps=[dict(name=label, status='completed', conclusion='success', number=number)
                                         for number, label in enumerate(labels, 1)]))
        self.run = dict(id=42, run_attempt=1, run_number=250, head_sha='a'*40, head_branch='v3.1.0', event='push',
                        path='.github/workflows/sdk-preview-release.yml', status='completed',
                        repository={'id':1306396623}, head_repository={'id':1306396623},
                        actor={'id':555,'login':'alice'}, triggering_actor={'id':555,'login':'alice'})

    def verify(self, **changes):
        args = dict(identity=self.identity, run=self.run, jobs=self.jobs, total_count=len(self.jobs))
        return round_evidence.validate(**(args | changes))

    def test_full_success_and_original_failed_upload_run(self):
        facts = self.verify()
        self.assertEqual(facts['regression']['run'], 42)
        self.assertEqual(facts['package_verification']['build'], 250)

    def test_each_job_failure_cancellation_or_cross_round_rejected(self):
        for name in round_evidence.EXTRA:
            for field, value in [('conclusion','failure'), ('conclusion','cancelled'), ('run_id', 99),
                                 ('run_attempt', 2), ('head_sha','b'*40)]:
                jobs = copy.deepcopy(self.jobs)
                next(job for job in jobs if job['name'] == name)[field] = value
                with self.subTest(name=name, field=field, value=value), self.assertRaises(ValueError):
                    self.verify(jobs=jobs)
        with self.assertRaises(ValueError):
            self.verify(total_count=len(self.jobs)+1)
        with self.assertRaises(ValueError):
            self.verify(run=self.run | {'run_number':251})


if __name__ == '__main__':
    unittest.main()
