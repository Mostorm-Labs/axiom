import copy
import unittest

from tools.release import recovery_admission
from tools.release.tests.test_round_evidence import RoundEvidence


class RecoveryAdmissionTests(unittest.TestCase):
    def setUp(self):
        fixture = RoundEvidence()
        fixture.setUp()
        sha, repo = 'a' * 40, 'Mostorm-Labs/axiom'
        self.event = dict(repository=repo, repository_id=1306396623, event='workflow_dispatch',
            ref='refs/heads/main', workflow_ref=repo+'/.github/workflows/release-recovery.yml@refs/heads/main',
            workflow_sha=sha, control_sha=sha, sha=sha, tag_ref='refs/tags/v3.1.0',
            run_id=43, source_run=42, attempt=1, actor='alice', triggering_actor='alice', actor_id=555,
            runner_name='Hosted runner', runner_environment='github-hosted', runner_os='Linux', runner_arch='X64')
        user = {'id':555, 'login':'alice', 'type':'User'}
        current = dict(id=43, path='.github/workflows/release-recovery.yml', event='workflow_dispatch',
            head_branch='main', head_sha=sha, run_attempt=1, status='in_progress',
            repository={'id':1306396623}, head_repository={'id':1306396623}, actor=user, triggering_actor=user)
        assigned = dict(id=99, name='Resume same-batch publication', status='in_progress', run_id=43,
            run_attempt=1, head_sha=sha, runner_name='Hosted runner', runner_id=20,
            runner_group_name='GitHub Actions', labels=['ubuntu-24.04'])
        self.paths = {'collaborators/alice/permission': {'permission':'maintain','user':user},
            'branches/main':{'commit':{'sha':sha}}, 'actions/runs/43':current, 'actions/runs/42':fixture.run,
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

    def test_rejects_failed_original_evidence_or_changed_tag(self):
        for path, mutate in [
            ('collaborators/alice/permission', lambda value: value.update(permission='write')),
            ('git/tags/'+'e'*40, lambda value: value['object'].update(sha='f'*40)),
            ('actions/runs/42', lambda value: value.update(status='in_progress')),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1',
             lambda value: value['jobs'][0].update(conclusion='cancelled')),
            ('actions/runs/43/attempts/1/jobs?per_page=100&page=1',
             lambda value: value['jobs'][0].update(runner_group_name='Default'))]:
            original = copy.deepcopy(self.paths[path])
            mutate(self.paths[path])
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.collect()
            self.paths[path] = original
