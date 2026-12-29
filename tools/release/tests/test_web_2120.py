"""No external calls. Test the frozen Web evidence exceptions."""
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
        paths = ['tools/release/web_2120.py', 'tools/release/tests/test_web_2120.py', 'docs/sdk-version-pr.md']
        for parent, extra in [(gate.CONTROL, []), (gate.SDK, []), (gate.CONTROL, ['sdk/web/axiom.mjs'])]:
            with patch.object(gate.subprocess, 'check_output',
                              side_effect=['control', parent, '\n'.join(paths + extra), '']):
                if parent == gate.CONTROL and not extra:
                    gate.verify_control('control')
                else:
                    with self.assertRaises(ValueError):
                        gate.verify_control('control')

    def test_old_authorization_or_foreign_run_is_rejected(self):
        c = dict(run='17', build='8', sha=gate.SDK, tree=gate.TREE, version='2.12.0')
        relation = dict(gate.PR309, pr=310, base=gate.CONTROL, merge='control')
        extra = dict(instruction=gate.INSTRUCTION, review='b'*64, controlPR=relation,
                     prior=dict(instruction=gate.OWNER309, review=gate.REVIEW309, controlPR=gate.PR309))
        evidence = dict(instruction=gate.w.INSTRUCTION,
                        toolsReview='1f722ef0700e6cd8a3669a8eef3371602d8d6b9ebad4fd209e10cdad7f1bcddf',
                        versionReview='6672937c29b008545110a8377d2b6bdc90828f7c645f97a5308fbe38461c73c2')
        record = dict(gate.w.release_record(c, gate.VERSION_PR, {}), evidence=evidence, continuation=extra)
        with patch.object(gate.w, 'reviewed_merge', return_value={}), patch.object(gate, 'verify_tools'):
            gate.verify_record(c, 'control', record.copy())
            for change in (dict(continuation=dict(extra, prior={})), dict(continuation=dict(extra, review=gate.REVIEW309)),
                           dict(candidate=dict(c, run='18')), dict(continuation=dict(extra, instruction='')),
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

    def test_309_requires_cancelled_run_and_successful_web_steps(self):
        run = dict(check_suite_id=142350581035, status='completed', conclusion='cancelled')
        jobs = [dict(id=i, name=str(i), status='completed', conclusion='success',
                     steps=[dict(name=s, number=26, conclusion='success') for s in labels])
                for i, labels in gate.STEPS309.items()]
        jobs.extend(dict(id=i, name=str(i), status='completed', conclusion='skipped') for i in range(49))
        with patch.object(gate, 'verify_bridge', return_value=(run, jobs)):
            with self.assertRaises(ValueError):
                gate.verify_309()
            with patch.object(gate, 'OUTCOMES309', gate.jobs_digest(jobs)):
                gate.verify_309()
                with patch.dict(run, conclusion='success'), self.assertRaises(ValueError):
                    gate.verify_309()
                for job in jobs[:5]:
                    for step in job['steps']:
                        with patch.dict(step, conclusion='skipped'), self.assertRaises(ValueError):
                            gate.verify_309()

    def test_tools_need_applicable_checks_even_before_aggregate(self):
        r = dict(gate.PR309, pr=310, base=gate.CONTROL, merge='control')
        run = dict(status='in_progress', conclusion=None)
        jobs = [dict(name=name, status='completed', conclusion='success',
                     steps=[dict(name=s, conclusion='success') for s in gate.STEPS309[162886008719]])
                for name in ('classify', 'ci', 'docs', 'admission-fixtures', 'release')]
        with patch.object(gate, 'verify_bridge', return_value=(run, jobs)):
            gate.verify_tools(r, 'control')
            for job in jobs:
                with patch.dict(job, conclusion='skipped'), self.assertRaises(ValueError):
                    gate.verify_tools(r, 'control')
            jobs.extend([dict(name='headless / Hosted Mac verification', conclusion='cancelled'),
                         dict(name='pr-gate', conclusion='failure')])
            with patch.dict(run, status='completed', conclusion='cancelled'):
                gate.verify_tools(r, 'control')
                for outcome in ('cancelled', 'failure', 'skipped', None):
                    with patch.dict(jobs[4], conclusion=outcome), self.assertRaises(ValueError):
                        gate.verify_tools(r, 'control')
                with patch.dict(jobs[4]['steps'][1], conclusion='failure'), self.assertRaises(ValueError):
                    gate.verify_tools(r, 'control')
                with patch.dict(jobs[5], conclusion='failure'), self.assertRaises(ValueError):
                    gate.verify_tools(r, 'control')
