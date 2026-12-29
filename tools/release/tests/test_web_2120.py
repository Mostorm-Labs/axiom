"""No external calls. Test the single frozen Web evidence exception."""
from unittest import TestCase
from unittest.mock import patch

from tools.release import web_2120 as gate


class WebEvidence(TestCase):
    def test_run_is_exact_and_cannot_be_replaced(self):
        repo = dict(id=gate.version_pr.RID)
        run = dict(id=gate.RUN, check_suite_id=142218191722, run_attempt=1,
                   repository=repo, head_repository=repo, event='pull_request', head_sha=gate.HEAD,
                   path='.github/workflows/pr-gate.yml', workflow_id=464187055,
                   display_title=f'verify #306 main {gate.TOOLS} {gate.TESTED} 30 hosted',
                   status='completed', conclusion='cancelled')
        page = dict(total_count=1, workflow_runs=[run])
        with patch.object(gate, 'api', return_value=page), patch.object(gate, 'verify_jobs') as jobs:
            gate.verify_run()
            for key, value in dict(id=1, head_sha='other', run_attempt=2, status='queued',
                                   conclusion='success', event='push', display_title='other').items():
                with patch.dict(run, {key:value}), self.assertRaises(ValueError):
                    gate.verify_run()
            with patch.dict(page, total_count=2), self.assertRaises(ValueError):
                gate.verify_run()
            jobs.assert_called_once()

    def test_every_required_job_and_step_must_have_succeeded(self):
        jobs = [dict(id=n, name=name, run_id=gate.RUN, run_attempt=1, head_sha=gate.HEAD,
                     status='completed', conclusion='success',
                     steps=[dict(name=s, conclusion='success') for s in steps])
                for n, (name, steps) in gate.REQUIRED.items()]
        jobs.extend(dict(jobs[0], id=i, name=str(i)) for i in range(54-len(jobs)))
        page = dict(total_count=54, jobs=jobs)
        with self.assertRaises(ValueError):
            gate.verify_jobs(page)
        with patch.object(gate, 'OUTCOMES', gate.jobs_digest(jobs)):
            gate.verify_jobs(page)
            for job in jobs[:len(gate.REQUIRED)]:
                for obj in [job, *job['steps']]:
                    for result in ('skipped', 'failure', None, 'cancelled'):
                        with patch.dict(obj, conclusion=result), self.assertRaises(ValueError):
                            gate.verify_jobs(page)

    def test_control_checkout_is_separate_and_direct_child(self):
        paths = ['.github/workflows/web-only.yml', 'tools/ci/classify.py', 'tools/release/web_2120.py',
                 'tools/release/tests/test_web_2120.py', 'tools/release/tests/release-entry.test.cjs',
                 'docs/sdk-version-pr.md']
        for parent, extra in [(gate.SDK, []), ('other', []), (gate.SDK, ['sdk/web/axiom.mjs'])]:
            with patch.object(gate.subprocess, 'check_output',
                              side_effect=['control', parent, '\n'.join(paths + extra), '']):
                if parent == gate.SDK and not extra:
                    gate.verify_control('control')
                else:
                    with self.assertRaises(ValueError):
                        gate.verify_control('control')

    def test_old_authorization_or_foreign_run_is_rejected(self):
        c = dict(run='17', build='8', sha=gate.SDK, tree=gate.TREE, version='2.12.0')
        relation = dict(pr=309, base=gate.SDK, tested='a'*40, checks=1)
        extra = dict(instruction=gate.INSTRUCTION, review='b'*64, controlPR=relation)
        evidence = dict(instruction=gate.w.INSTRUCTION,
                        toolsReview='1f722ef0700e6cd8a3669a8eef3371602d8d6b9ebad4fd209e10cdad7f1bcddf',
                        versionReview='6672937c29b008545110a8377d2b6bdc90828f7c645f97a5308fbe38461c73c2')
        record = dict(gate.w.release_record(c, gate.VERSION_PR, {}), evidence=evidence, continuation=extra)
        with patch.object(gate.w, 'reviewed_merge', side_effect=lambda n,*args: relation if n == 309 else {}):
            gate.verify_record(c, 'control', record.copy())
            for change in (dict(candidate=dict(c, run='18')), dict(continuation=dict(extra, instruction='')),
                           dict(evidence=dict(evidence, versionReview='d'*64))):
                with self.assertRaises(ValueError):
                    gate.verify_record(c, 'control', dict(record, **change))

    def test_recovered_control_pr_cannot_authorize_a_fresh_dispatch(self):
        # Automatic recovery may turn the PR green on attempt 2. A first-attempt
        # release dispatch still needs independent first-attempt control evidence.
        repo = dict(id=gate.version_pr.RID)
        head, tested = 'a' * 40, 'b' * 40
        run = dict(id=17, run_number=8, run_attempt=2, head_sha=head,
                   repository=repo, head_repository=repo, event='pull_request',
                   path='.github/workflows/pr-gate.yml', workflow_id=464187055,
                   display_title=f'verify #309 main {gate.SDK} {tested} 6 hosted',
                   status='completed', conclusion='success')
        page = dict(total_count=1, workflow_runs=[run])
        with patch.object(gate.version_pr, 'api', side_effect=[page]) as api:
            with self.assertRaisesRegex(ValueError, 'Invalid version PR evidence'):
                gate.version_pr.validation(309, gate.SDK, head, tested, run['id'])
            api.assert_called_once_with(
                'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=' + head + '&per_page=100')
