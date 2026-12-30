import copy
import unittest

from tools.release import trusted_run


class TrustedRun(unittest.TestCase):
    def setUp(self):
        self.sha, self.tag_id = 'a'*40, 'b'*40
        self.actor = {'id': 55, 'login': 'alice', 'type': 'User'}
        self.event = dict(repository='Mostorm-Labs/axiom', repository_id=1306396623, event='push',
                          deleted=False, forced=False, sha=self.sha, ref='refs/tags/v3.1.0',
                          workflow_sha=self.sha, workflow_ref='Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@refs/tags/v3.1.0',
                          control_sha=self.sha, control_ref='Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main',
                          actor='alice', triggering_actor='alice', actor_id=55, run_id=42, attempt=1, build=17,
                          runner_name='windows-ci-01')
        run = dict(id=42, run_attempt=1, run_number=17, head_sha=self.sha, head_branch='v3.1.0', event='push',
                   path='.github/workflows/sdk-preview-release.yml', status='in_progress',
                   repository={'id': 1306396623}, head_repository={'id': 1306396623},
                   actor=self.actor, triggering_actor=self.actor)
        proof = dict(id=5, name='shadow-admission / admission', status='completed', conclusion='success',
                     run_id=42, run_attempt=1, head_sha=self.sha,
                     steps=[dict(name='Verify read-only tag admission', status='completed', conclusion='success')])
        producer = dict(id=6, name='sdk / Build and verify windows', status='in_progress', run_id=42, run_attempt=1,
                        head_sha=self.sha, runner_id=464, runner_name='windows-ci-01',
                        runner_group_name='windows-build-signing',
                        labels=['self-hosted', 'Windows', 'X64', 'build', 'windows-ci-01'])
        self.jobs = {'total_count': 2, 'jobs': [proof, producer]}
        self.paths = {
            'collaborators/alice/permission': {'permission': 'maintain', 'user': self.actor},
            'actions/runs/42': run, 'branches/main': {'commit': {'sha': self.sha}},
            'git/ref/tags/v3.1.0': {'object': {'type': 'tag', 'sha': self.tag_id}},
            'git/tags/'+self.tag_id: {'tag': 'v3.1.0', 'object': {'type': 'commit', 'sha': self.sha}},
            'actions/runs/42/attempts/1/jobs?per_page=100&page=1': self.jobs,
        }

    def admit(self, event=None, role='windows'):
        return trusted_run.admit(self.event if event is None else event, role,
                                 api=lambda path: copy.deepcopy(self.paths[path]))

    def test_exact_admitted_source_and_host(self):
        self.assertEqual(self.admit()['run'], 42)
        self.assertEqual(self.admit()['build'], 17)

    def test_authorized_manual_fresh_build_on_same_tag(self):
        self.paths['actions/runs/42']['event'] = 'workflow_dispatch'
        self.assertEqual(self.admit(self.event | {'event':'workflow_dispatch'})['build'], 17)

    def test_main_can_advance_when_source_and_control_are_ancestors(self):
        main = 'f'*40
        self.paths['branches/main']['commit']['sha'] = main
        key = 'compare/'+self.sha+'...'+main+'?per_page=1'
        self.paths[key] = {'status':'ahead', 'base_commit':{'sha':self.sha}, 'merge_base_commit':{'sha':self.sha}}
        self.assertEqual(self.admit()['sha'], self.sha)
        self.paths[key]['merge_base_commit']['sha'] = 'c'*40
        with self.assertRaises(ValueError):
            self.admit()

    def test_unauthorized_source_missing_proof_and_wrong_host_fail(self):
        for key, value in [('event','pull_request'), ('actor_id', False), ('triggering_actor','other'),
                           ('ref','refs/heads/main'), ('attempt',2), ('control_sha','bad'),
                           ('runner_name','windows-ci-02')]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.admit(self.event | {key:value})
        for path, mutate in [
            ('collaborators/alice/permission', lambda p: p.update(permission='write')),
            ('actions/runs/42', lambda p: p.update(status='completed')),
            ('git/tags/'+self.tag_id, lambda p: p['object'].update(sha='f'*40)),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda p: p['jobs'][0].update(conclusion='failure')),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda p: p['jobs'][1].update(runner_id=465)),
            ('actions/runs/42/attempts/1/jobs?per_page=100&page=1', lambda p: p.update(total_count=3)),
        ]:
            old = copy.deepcopy(self.paths[path])
            mutate(self.paths[path])
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.admit()
            self.paths[path] = old

    def test_apple_assignment_requires_exact_host_and_control(self):
        event = self.event | {'runner_name':'mac-ci-arm64-03-Gin',
                              'control_ref':'Mostorm-Labs/axiom/.github/workflows/rn-execute.yml@refs/heads/main'}
        self.jobs['jobs'][1].update(name='sdk / native-sdk / native (apple)', runner_id=666,
                                    runner_name='mac-ci-arm64-03-Gin', runner_group_name='Default',
                                    labels=['self-hosted','macOS','ARM64','mac-ci-arm64-03'])
        self.assertEqual(self.admit(event, 'apple')['run'], 42)
        with self.assertRaises(ValueError):
            self.admit(event | {'runner_name':'mac-ci-arm64-02'}, 'apple')


if __name__ == '__main__':
    unittest.main()
