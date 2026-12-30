import copy
import json
from pathlib import Path
import tempfile
import unittest

from tools.release import recovery_admission
from tools.release.tests import test_round_evidence as _fixture_test_round_evidence


class RecoveryAdmissionTests(unittest.TestCase):
    def setUp(self):
        fixture = _fixture_test_round_evidence.RoundEvidence()
        fixture.setUp()
        sha, repo = 'a' * 40, 'Mostorm-Labs/axiom'
        self.event = dict(repository=repo, repository_id=1306396623, event='workflow_dispatch',
            ref='refs/heads/main', workflow_ref=repo+'/.github/workflows/release-recovery.yml@refs/heads/main',
            workflow_sha=sha, control_sha=sha, sha=sha, tag_ref='refs/tags/v3.1.0',
            run_id=43, source_run=42, source_attempt=1, attempt=1, actor='alice', triggering_actor='alice', actor_id=555,
            runner_name='Hosted runner', runner_environment='github-hosted', runner_os='Linux', runner_arch='X64')
        user = {'id':555, 'login':'alice', 'type':'User'}
        current = dict(id=43, path='.github/workflows/release-recovery.yml', event='workflow_dispatch',
            head_branch='main', head_sha=sha, run_attempt=1, status='in_progress',
            repository={'id':1306396623}, head_repository={'id':1306396623}, actor=user, triggering_actor=user)
        assigned = dict(id=99, name='Resume same-batch publication', status='in_progress', run_id=43,
            run_attempt=1, head_sha=sha, runner_name='Hosted runner', runner_id=20,
            runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
        self.paths = {'collaborators/alice/permission': {'permission':'maintain','user':user},
            'branches/main':{'commit':{'sha':sha}}, 'actions/runs/43':current, 'actions/runs/42/attempts/1':fixture.run,
            'actions/runs/43/attempts/1/jobs?per_page=100&page=1':{'total_count':1, 'jobs':[assigned]},
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1':{'total_count':len(fixture.jobs), 'jobs':fixture.jobs},
            'git/ref/tags/v3.1.0':{'object':{'type':'tag','sha':'e'*40}},
            'git/tags/'+'e'*40:{'tag':'v3.1.0','object':{'type':'commit','sha':sha}}}

    def collect(self, event=None):
        return recovery_admission.collect(event or self.event, api=lambda path:copy.deepcopy(self.paths[path]))

    def test_valid_failed_publication_recovers_original_identity(self):
        identity, facts = self.collect()
        self.assertEqual((identity['run'], identity['build']), (42, 250))
        self.assertEqual(facts['regression']['run'], 42)

    def test_invalid_invocation_and_identity_rejected(self):
        for changes in ({'ref':'refs/heads/feature'}, {'event':'push'}, {'source_run':43},
                        {'sha':'b'*40}, {'tag_ref':'refs/tags/v3.1.1'}, {'attempt':2},
                        {'runner_environment':'self-hosted'}, {'triggering_actor':'bob'}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.collect(self.event | changes)

    def test_recovery_retry_requires_both_actors_to_be_authorized(self):
        bob = {'id':777,'login':'bob','type':'User'}
        self.paths['collaborators/bob/permission'] = {'permission':'maintain','user':copy.deepcopy(bob)}
        self.paths['actions/runs/43']['triggering_actor'] = dict(bob)
        event = self.event | {'triggering_actor':'bob'}
        self.assertEqual(self.collect(event)[0]['run'],42)
        self.paths['collaborators/bob/permission']['permission'] = 'write'
        with self.assertRaises(ValueError): self.collect(event)
        self.paths['collaborators/bob/permission']['permission'] = 'maintain'
        with self.assertRaises(ValueError): self.collect(self.event | {'triggering_actor':'mallory'})

    def test_current_main_may_advance_while_both_sources_remain_ancestors(self):
        self.paths['branches/main']['commit']['sha'] = 'b'*40
        self.paths['compare/'+'a'*40+'...'+'b'*40+'?per_page=1'] = {
            'status':'ahead', 'base_commit':{'sha':'a'*40}, 'merge_base_commit':{'sha':'a'*40}}
        self.assertEqual(self.collect()[0]['run'], 42)
        self.paths['compare/'+'a'*40+'...'+'b'*40+'?per_page=1']['status'] = 'diverged'
        with self.assertRaises(ValueError): self.collect()

    def test_recovery_job_can_retry_with_same_original_batch(self):
        self.paths['actions/runs/43']['run_attempt'] = 2
        jobs = copy.deepcopy(self.paths['actions/runs/43/attempts/1/jobs?per_page=100&page=1'])
        jobs['jobs'][0]['run_attempt'] = 2
        self.paths['actions/runs/43/attempts/2/jobs?per_page=100&page=1'] = jobs
        self.assertEqual(self.collect(self.event | {'attempt':2})[0]['run'], 42)
        jobs['jobs'][0]['run_attempt'] = 1
        with self.assertRaises(ValueError): self.collect(self.event | {'attempt':2})

    def test_original_attempt_is_selected_independently_of_recovery_attempt(self):
        original = copy.deepcopy(self.paths['actions/runs/42/attempts/1'])
        original['run_attempt'] = 2
        self.paths['actions/runs/42/attempts/2'] = original
        jobs = copy.deepcopy(self.paths['actions/runs/42/attempts/1/jobs?per_page=100&page=1'])
        for job in jobs['jobs']:
            job['run_attempt'] = 2
        self.paths['actions/runs/42/attempts/2/jobs?per_page=100&page=1'] = jobs
        identity, _ = self.collect(self.event | {'source_attempt':2})
        self.assertEqual(identity['attempt'], 2)
        jobs['jobs'][0]['run_attempt'] = 1
        with self.assertRaises(ValueError): self.collect(self.event | {'source_attempt':2})

    def test_notification_role_requires_its_own_live_assignment(self):
        jobs = self.paths['actions/runs/43/attempts/1/jobs?per_page=100&page=1']['jobs']
        jobs[0]['name'] = 'Notify recovered release'
        identity, _ = recovery_admission.collect(self.event, role='notify',
            api=lambda path:copy.deepcopy(self.paths[path]))
        self.assertEqual(identity['run'], 42)
        with self.assertRaises(ValueError): self.collect()

    def test_dispatch_inputs_require_explicit_source_tag_and_sha(self):
        with tempfile.TemporaryDirectory() as directory:
            event = Path(directory)/'event.json'
            event.write_text(json.dumps({'inputs':{'source_run':'42', 'source_attempt':'1', 'reviewed_sha':'a'*40, 'tag':'v3.1.0'}}))
            values = dict(GITHUB_EVENT_PATH=str(event), GITHUB_REPOSITORY='Mostorm-Labs/axiom',
                GITHUB_REPOSITORY_ID='1306396623', GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_REF='refs/heads/main',
                GITHUB_WORKFLOW_REF=self.event['workflow_ref'], GITHUB_WORKFLOW_SHA='a'*40, GITHUB_SHA='a'*40,
                GITHUB_RUN_ID='43', GITHUB_RUN_ATTEMPT='1', GITHUB_ACTOR='alice', GITHUB_ACTOR_ID='555',
                GITHUB_TRIGGERING_ACTOR='alice', RUNNER_NAME='Hosted runner', RUNNER_ENVIRONMENT='github-hosted',
                RUNNER_OS='Linux', RUNNER_ARCH='X64')
            self.assertEqual(recovery_admission.event_from_environment(values), self.event)
            event.write_text(json.dumps({'inputs':{'source_run':'42', 'source_attempt':'1', 'reviewed_sha':'main', 'tag':'v3.1.0'}}))
            with self.assertRaises(ValueError): recovery_admission.event_from_environment(values)

    def test_rejects_failed_original_evidence_or_changed_tag(self):
        for path, mutate in [
            ('collaborators/alice/permission', lambda value: value.update(permission='write')),
            ('git/tags/'+'e'*40, lambda value: value['object'].update(sha='f'*40)),
            ('actions/runs/42/attempts/1', lambda value: value.update(status='in_progress')),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1',
             lambda value: value['jobs'][0].update(conclusion='cancelled')),
            ('actions/runs/43/attempts/1/jobs?per_page=100&page=1',
             lambda value: value['jobs'][0].update(runner_group_name='Default'))]:
            original = copy.deepcopy(self.paths[path])
            mutate(self.paths[path])
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.collect()
            self.paths[path] = original
