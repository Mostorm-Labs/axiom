import copy
import unittest

from tools.release import version_release


class GenericVersionEvidence(unittest.TestCase):
    def setUp(self):
        self.sha, self.base, self.head, self.tested = ('a'*40, 'b'*40, 'c'*40, 'd'*40)
        self.user = {'id': 555, 'login': 'alice', 'type': 'User'}
        repo = {'id': 1306396623}
        self.pr = dict(number=12, title='Axiom SDK v3.1.0', draft=False, merged=True,
                       merged_at='2026-01-01T00:01:00Z', merged_by=self.user,
                       merge_commit_sha=self.sha, user={'id': 777},
                       base={'sha': self.base, 'ref': 'main', 'repo': repo},
                       head={'sha': self.head, 'ref': 'release/v3.1.0', 'repo': repo})
        step_names = {'sdk / SDK web': 'Build, test and verify package consumer',
                      'pr-gate': 'Validate selected jobs'}
        jobs = [dict(name=name, run_id=7, run_attempt=2, head_sha=self.head, status='completed',
                     conclusion='success', runner_id=20, steps=[dict(name=step, status='completed', conclusion='success')])
                for name, step in step_names.items()]
        self.paths = {
            'git/commits/'+self.sha: dict(sha=self.sha, parents=[{'sha': self.base}, {'sha': self.head}],
                                          tree={'sha': 'e'*40}, verification={'verified': True}),
            'git/commits/'+self.tested: dict(sha=self.tested, parents=[{'sha': self.base}, {'sha': self.head}],
                                             tree={'sha': 'e'*40}),
            'commits/'+self.sha+'/pulls?per_page=100': [{'number': 12}], 'pulls/12': self.pr,
            'collaborators/alice/permission': {'user': self.user, 'permission': 'maintain'},
            'pulls/12/reviews?per_page=100': [],
            'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha='+self.head+'&per_page=100':
                {'total_count': 1, 'workflow_runs': [dict(id=7, run_number=3, run_attempt=2, head_sha=self.head,
                    event='pull_request', path='.github/workflows/pr-gate.yml', repository=repo, head_repository=repo,
                    status='completed', conclusion='success', updated_at='2026-01-01T00:00:00Z',
                    display_title=f'verify #12 main {self.base} {self.tested} 6 linux')]},
            'actions/runs/7/attempts/2/jobs?per_page=100': {'total_count': len(jobs), 'jobs': jobs},
        }

    def verify(self):
        return version_release.evidence(self.sha, self.tested, 7, '3.1.0',
                                        api=lambda path: copy.deepcopy(self.paths[path]))

    def test_maintainer_and_successful_retry(self):
        self.assertEqual(self.verify(), (self.base, self.pr))

    def test_pure_version_pr_allows_descriptive_branch_and_title(self):
        self.paths['pulls/12']['title'] = 'Prepare next SDK'
        self.paths['pulls/12']['head']['ref'] = 'release/next-sdk'
        self.assertEqual(self.verify()[0], self.base)

    def test_static_version_sync_needs_each_real_step_and_no_extra_build(self):
        response = self.paths["actions/runs/7/attempts/2/jobs?per_page=100"]
        web, gate = response["jobs"]
        def job(name, step):
            return web | {"name": name, "steps": [dict(name=step, status="completed", conclusion="success")]}
        classify = job("classify", "Retain comparison for this attempt")
        identity = job("identity", "Validate synchronized SDK version")
        jobs = [classify, identity, gate, web | {"conclusion": "skipped", "steps": []}]
        response.update(total_count=len(jobs), jobs=jobs)
        self.assertEqual(self.verify()[0], self.base)
        for item in (classify, identity, gate):
            for change in ({"conclusion": "skipped"}, {"run_attempt": 1}, {"steps": []},
                           {"steps": item["steps"] * 2}, {"steps": [item["steps"][0] | {"conclusion": "failure"}]}):
                with self.subTest(job=item["name"], change=change), self.assertRaises(ValueError):
                    response["jobs"] = [j | change if j is item else j for j in jobs]
                    self.verify()
        with self.assertRaises(ValueError):
            response["jobs"] = [classify, identity, gate, web]
            self.verify()

    def test_later_metadata_and_other_pr_do_not_replace_verification(self):
        history = self.paths['actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha='+self.head+'&per_page=100']
        original = history['workflow_runs'][0]
        history['workflow_runs'] += [
            original | {'id': 8, 'run_number': 4, 'display_title': original['display_title'].replace('verify', 'metadata', 1)},
            original | {'id': 9, 'run_number': 5, 'display_title': original['display_title'].replace('#12', '#13', 1)},
        ]
        history['total_count'] = 3
        self.assertEqual(self.verify(), (self.base, self.pr))
        history['workflow_runs'].append(original | {'id': 10, 'run_number': 6, 'conclusion': 'failure'})
        history['total_count'] = 4
        with self.assertRaises(ValueError):
            self.verify()

    def test_ambiguous_or_incomplete_verification_history_is_rejected(self):
        history = self.paths['actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha='+self.head+'&per_page=100']
        original = history['workflow_runs'][0]
        for extra in ({'run_number': original['run_number'], 'display_title': 'metadata'},
                      {'run_number': 4}, {'run_number': True, 'display_title': 'metadata'}):
            history['workflow_runs'].append(extra)
            history['total_count'] = 2
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                self.verify()
            history['workflow_runs'].pop()
        history['total_count'] = 2
        with self.assertRaises(ValueError):
            self.verify()

    def test_invalid_evidence_rejected(self):
        for path, mutate in [
            ('collaborators/alice/permission', lambda p: p.update(permission='write')),
            ('pulls/12', lambda p: p.update(merge_commit_sha='f'*40)),
            ('pulls/12', lambda p: p['base'].update(ref='other')),
            ('git/commits/'+self.sha, lambda p: p['verification'].update(verified=False)),
            ('git/commits/'+self.tested, lambda p: p['tree'].update(sha='f'*40)),
            ('actions/runs/7/attempts/2/jobs?per_page=100', lambda p: p['jobs'][0].update(conclusion='failure')),
            ('actions/runs/7/attempts/2/jobs?per_page=100', lambda p: p['jobs'][0].update(run_attempt=1)),
            ('actions/runs/7/attempts/2/jobs?per_page=100', lambda p: p.update(total_count=99)),
            ('pulls/12/reviews?per_page=100', lambda p: p.append(dict(id=8, state='CHANGES_REQUESTED',
                                                                     user={'id': 1}))),
        ]:
            saved = copy.deepcopy(self.paths[path])
            mutate(self.paths[path])
            with self.subTest(path=path), self.assertRaises(ValueError):
                self.verify()
            self.paths[path] = saved


if __name__ == '__main__':
    unittest.main()
