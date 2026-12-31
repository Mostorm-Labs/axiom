import copy
import unittest
from unittest.mock import patch

from tools.release import producer_evidence


class ProducerEvidence(unittest.TestCase):
    def setUp(self):
        self.sha = "a" * 40
        self.jobs = [dict(id=i, name=name, run_id=42, run_attempt=1, head_sha=self.sha,
                          status="completed", conclusion="success",
                          runner_id=producer_evidence.FIXED_RUNNERS.get(name, (i, '', ''))[0],
                          runner_name=producer_evidence.FIXED_RUNNERS.get(name, (i, '', ''))[1],
                          runner_group_name=producer_evidence.FIXED_RUNNERS.get(name, (i, '', ''))[2],
                          runner_group_id=1, labels=['self-hosted','macOS','ARM64','mac-ci-arm64-03'],
                          steps=[dict(name=step, status="completed", conclusion="success", number=number)
                                 for number, step in enumerate(producer_evidence.ORDER[name], 1)])
                     for i, (name, steps) in enumerate(producer_evidence.REQUIRED.items(), 1)]

    def validate(self, jobs=None, **kwargs):
        jobs = self.jobs if jobs is None else jobs
        values = dict(run_id=42, attempt=1, revision=self.sha, total_count=len(jobs), jobs=jobs)
        values.update(kwargs)
        return producer_evidence.validate(**values)

    def test_exact_jobs_and_steps(self):
        self.assertTrue(self.validate())
        apple = next(job for job in self.jobs if job['name'] == 'sdk / native-sdk / native (apple)')
        apple['runner_group_name'] = 'default'
        self.assertTrue(self.validate())
        for field, value in [('runner_group_id', None), ('runner_group_id', 2), ('runner_group_id', True),
                             ('runner_group_name', 'DEFAULT'), ('labels', ['macOS'])]:
            with self.subTest(field=field), patch.dict(apple, {field:value}), self.assertRaises(ValueError):
                self.validate()

    def test_later_attempt_requires_every_producer_from_that_attempt(self):
        jobs = [job | {'run_attempt': 2} for job in self.jobs]
        self.assertTrue(self.validate(jobs, attempt=2))
        jobs[0]['run_attempt'] = 1
        with self.assertRaises(ValueError):
            self.validate(jobs, attempt=2)

    def test_missing_stale_ambiguous_or_failed_evidence(self):
        for field, value in (("run_id", 43), ("run_attempt", 2), ("run_attempt", True), ("head_sha", "b" * 40),
                             ("status", "in_progress"), ("conclusion", "failure"), ("runner_id", 0)):
            jobs = copy.deepcopy(self.jobs)
            jobs[0][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.validate(jobs)
        for name in producer_evidence.FIXED_RUNNERS:
            for field, value in (('runner_id', 999), ('runner_name', 'other'), ('runner_group_name', 'other')):
                jobs = copy.deepcopy(self.jobs)
                next(job for job in jobs if job['name'] == name)[field] = value
                with self.subTest(name=name, field=field), self.assertRaises(ValueError):
                    self.validate(jobs)
        for name in producer_evidence.FIXED_RUNNERS:
            jobs = copy.deepcopy(self.jobs)
            steps = next(job for job in jobs if job['name'] == name)['steps']
            steps[0]['number'], steps[-1]['number'] = steps[-1]['number'], steps[0]['number']
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'out of order'):
                self.validate(jobs)
        for jobs in (self.jobs[:-1], self.jobs + [copy.deepcopy(self.jobs[0])]):
            with self.assertRaises(ValueError):
                self.validate(jobs)
        jobs = copy.deepcopy(self.jobs)
        jobs[0]["steps"][0]["conclusion"] = "skipped"
        with self.assertRaises(ValueError):
            self.validate(jobs)
        with self.assertRaises(ValueError):
            self.validate(total_count=4)


if __name__ == "__main__":
    unittest.main()
