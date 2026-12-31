import copy
import unittest

from tools.release import producer_evidence, round_evidence
from tools.release.tests import test_parallel_policy as _fixture_test_parallel_policy
from tools.release.tests import test_producer_evidence as _fixture_test_producer_evidence


class RoundEvidence(unittest.TestCase):
    def setUp(self):
        identity = _fixture_test_parallel_policy.ParallelPolicy()
        identity.setUp()
        self.identity = identity.identity
        producer = _fixture_test_producer_evidence.ProducerEvidence()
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

    def test_shadow_workflow_is_read_only_and_waits_for_cleanup(self):
        from pathlib import Path
        root = Path(round_evidence.__file__).resolve().parents[2]
        text = (root/'.github/workflows/sdk-execute.yml').read_text()
        job = text.split('  round-shadow:\n', 1)[1].split('  auto-ready:\n', 1)[0]
        self.assertIn('cleanup-delivery', job)
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", job)
        self.assertIn('python3 -m tools.release.round_evidence', job)
        self.assertIn('contents: read', job)
        self.assertIn('actions: read', job)
        for forbidden in ('secrets.', 'contents: write', 'actions: write'):
            self.assertNotIn(forbidden, job)
        self.assertLess(job.index('Verify trusted control before checkout'), job.index('actions/checkout'))

    def test_verifier_source_is_checked_before_private_identity_is_exposed(self):
        from pathlib import Path
        root = Path(round_evidence.__file__).resolve().parents[2]
        text = (root/'.github/workflows/sdk-execute.yml').read_text()
        job = text.split('  verify-release:\n', 1)[1].split('  cleanup-delivery:\n', 1)[0]
        guard = job.index('Verify same-run verifier source (shadow)')
        identity = job.index('secrets.AXIOM_RELEASE_IDENTITY')
        self.assertLess(guard, identity)
        self.assertIn('axiom-release-verify', job)
        self.assertIn('AXIOM_AUTO_VERIFY:', job)
        self.assertNotIn('secrets.', job[:guard])

    def test_full_success_and_original_failed_upload_run(self):
        facts = self.verify()
        self.assertEqual(facts['regression']['run'], 42)
        self.assertEqual(facts['package_verification']['build'], 250)

    def test_real_default_group_is_bound_for_publication_and_notification(self):
        apple = next(job for job in self.jobs if job['name'] == 'sdk / native-sdk / native (apple)')
        apple['runner_group_name'] = 'default'
        sha = '089070f23af15765d5c68cb00df914ecc040537e'
        self.identity.update(sha=sha, ref='refs/tags/v2.12.3', version='2.12.3', build=254,
                             event='workflow_dispatch', tag_sha=sha)
        self.run.update(head_sha=sha, head_branch='v2.12.3', run_number=254, event='workflow_dispatch')
        for job in self.jobs:
            job['head_sha'] = sha
        # Both the publication and notification paths derive this same full-batch evidence.
        for _ in ('publication', 'notification'):
            self.assertEqual(self.verify()['package_verification']['run'], 42)
        for field, value in [('runner_group_id', None), ('runner_group_id', 2),
                             ('runner_id', 490), ('runner_name', 'other'), ('labels', ['macOS'])]:
            jobs = copy.deepcopy(self.jobs)
            next(job for job in jobs if job['name'] == apple['name'])[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.verify(jobs=jobs)

    def test_live_source_and_control_are_independently_authenticated(self):
        sha, ref = 'a'*40, 'refs/tags/v3.1.0'
        event = dict(repository='Mostorm-Labs/axiom', repository_id=1306396623, event='push',
                     deleted=False, forced=False, sha=sha, ref=ref, workflow_sha=sha,
                     workflow_ref='Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+ref,
                     control_sha=sha, control_ref='Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main',
                     actor='alice', actor_id=555, triggering_actor='alice', run_id=42, attempt=1, build=250)
        values = {
            'collaborators/alice/permission': {'permission':'maintain', 'user':{'id':555,'login':'alice','type':'User'}},
            'branches/main': {'commit':{'sha':sha}},
            'git/ref/tags/v3.1.0': {'object':{'type':'tag','sha':'e'*40}},
            'git/tags/'+'e'*40: {'tag':'v3.1.0','object':{'type':'commit','sha':sha}},
            'actions/runs/42':self.run,
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1': {'total_count':len(self.jobs),'jobs':self.jobs},
        }
        def api(path): return copy.deepcopy(values[path])
        identity, facts = round_evidence.collect(event, api=api)
        self.assertEqual(identity['run'], 42)
        self.assertEqual(facts['g0']['build'], 250)
        top = event | {'control_ref':event['workflow_ref']}
        self.assertEqual(round_evidence.collect(top, api=api)[0]['run'], 42)
        with self.assertRaises(ValueError):
            round_evidence.collect(top | {'control_sha':'c'*40}, api=api)
        dispatch = event | {'event':'workflow_dispatch', 'dispatch_inputs':{
            'publish_release':'true', 'reviewed_sha':sha, 'web_formal':'false', 'web_preview':'off',
            'protocol_validate':'false', 'protocol_publish':'false', 'browser_probe_only':'false'}}
        values['actions/runs/42']['event'] = 'workflow_dispatch'
        self.assertEqual(round_evidence.collect(dispatch, api=api)[0]['event'], 'workflow_dispatch')
        with self.assertRaises(ValueError):
            round_evidence.collect(dispatch | {'dispatch_inputs':{'publish_release':'false', 'reviewed_sha':sha}}, api=api)
        values['actions/runs/42']['event'] = 'push'
        values['collaborators/alice/permission']['permission'] = 'write'
        with self.assertRaises(ValueError):
            round_evidence.collect(event, api=api)
        values['collaborators/alice/permission']['permission'] = 'maintain'
        values['git/tags/'+'e'*40]['object']['sha'] = 'f'*40
        with self.assertRaises(ValueError):
            round_evidence.collect(event, api=api)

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
