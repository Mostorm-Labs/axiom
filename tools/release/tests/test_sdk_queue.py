from contextlib import redirect_stdout
from importlib.util import module_from_spec, spec_from_file_location
from io import StringIO
from pathlib import Path
from unittest import TestCase
from urllib.error import HTTPError

spec = spec_from_file_location('route', Path(__file__).resolve().parents[3]/'.github/routing/sdk_route.py')
route = module_from_spec(spec)
spec.loader.exec_module(route)


class QueueTests(TestCase):
    def watch(self, states, lane='local', role='g1'):
        self.cancels = []
        clock = [295]
        base = dict(id=1, steps=[], name=f'rn / {lane} {role}', run_id=12, run_attempt=1, head_sha='abc', html_url='job',
                    status='queued', conclusion=None, created_at='1970-01-01T00:00:00Z',
                    runner_name=None, runner_id=0)
        if lane == 'hosted':
            base.update(runner_group_name='GitHub Actions', labels=['macos-15'])

        def request(path, body=None):
            if body is not None:
                self.assertEqual(path, 'runs/12/cancel')
                self.cancels.append(clock[0])
                return {}
            state = states.pop(0)
            if isinstance(state, int):
                raise HTTPError(path, state, 'API error', {}, None)
            guard = dict(base, name='rn / source / verify', id=9, **self.success)
            return {'total_count': 2, 'jobs': [guard | state.pop('guard', {}), {**base, **state}]}
        with redirect_stdout(StringIO()):
            return route.watch(12, role, lane, 'abc', request, lambda: clock[0],
                               lambda delay: clock.__setitem__(0, clock[0] + delay))

    mac = dict(runner_id=490, runner_name='mac-ci-arm64-02', runner_group_name='Default',
               runner_group_id=1, labels=['self-hosted', 'macOS', 'ARM64'])
    gin = mac | dict(runner_id=666, runner_name='mac-ci-arm64-03-Gin', runner_group_name='default')
    win = dict(runner_id=464, runner_name='windows-ci-01', runner_group_name='windows-build-signing')
    success = dict(status='completed', conclusion='success')
    cancelled = dict(status='completed', conclusion='cancelled')

    def test_confirmed_unassigned_cancellation_only(self):
        self.assertFalse(self.watch([{}, {}, {}, self.cancelled]))
        self.assertEqual(self.cancels, [300])
        with self.assertRaisesRegex(RuntimeError, 'Unconfirmed'):
            self.watch([{} for _ in range(25)])

    def test_assigned_at_deadline(self):
        for role, host in [('apple', self.mac)]:
            self.assertTrue(self.watch([{}, host, host | self.success], role=role))
            self.assertFalse(self.cancels)

    def test_both_verified_macs_for_each_portable_role(self):
        for role in ('apple', 'web', 'protocol', 'g0', 'g1', 'local-test'):
            for machine in (self.mac, self.gin):
                with self.subTest(role=role, runner=machine['runner_id']):
                    self.assertTrue(self.watch([{}, machine, machine | self.success], role=role))
                    self.assertFalse(self.cancels)

    def test_mac_mismatches_fail_without_fallback(self):
        for state in (self.gin | dict(runner_id=490), self.mac | dict(runner_id=666),
                      self.mac | dict(runner_id=999), self.mac | dict(runner_name='other'),
                      self.gin | dict(runner_group_id=2), self.gin | dict(runner_group_name='foreign'),
                      self.gin | dict(labels=['self-hosted', 'macOS', 'X64'])):
            with self.subTest(state=state), self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
                self.watch([state | self.success])
            self.assertFalse(self.cancels)
        with self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
            self.watch([self.mac, self.gin | self.success])
        with self.assertRaisesRegex(RuntimeError, 'Candidate failed'):
            self.watch([dict(runner_name=self.gin['runner_name']), {}, self.cancelled])
        self.assertFalse(self.cancels)
        with self.assertRaisesRegex(RuntimeError, 'Candidate failed'):
            self.watch([self.gin | dict(runner_id=0) | self.success])
        self.assertFalse(self.cancels)

    def test_assigned_failure_and_cancel_race(self):
        for result in ['failure', 'timed_out', 'cancelled']:
            with self.assertRaises(RuntimeError):
                self.watch([{}, {}, self.mac | self.cancelled | dict(conclusion=result)])
        with self.assertRaises(RuntimeError):
            self.watch([self.mac, self.cancelled])
        self.assertFalse(self.cancels)
        with self.assertRaises(RuntimeError):
            self.watch([self.cancelled])

    def test_child_requires_successful_source_and_exact_reusable_name(self):
        for change in [dict(guard=dict(conclusion='failure')), dict(guard=dict(run_id=13)),
                       dict(guard=dict(name='other / source / verify')), dict(name='local g1')]:
            with self.assertRaises(RuntimeError):
                self.watch([self.mac | self.success | change])
            self.assertFalse(self.cancels)

    def test_wrong_assignment_and_revision(self):
        for state in [self.win, dict(head_sha='bad'), dict(run_id=13), dict(run_attempt=2)]:
            with self.assertRaises(RuntimeError):
                self.watch([state])
            self.assertFalse(self.cancels)

    def test_owner_proof_and_cancel_races(self):
        for host in (self.mac, self.gin):
            self.assertEqual(self.watch([host | self.success], role='owner'), str(host['runner_id']))
        self.assertFalse(self.watch([{}, {}, self.cancelled], role='owner'))
        for change in (self.gin, dict(id=2), dict(runner_id=None), dict(runner_group_id=1)):
            with self.assertRaises(RuntimeError):
                self.watch([{}, {}, self.cancelled | change], role='owner')
        self.assertEqual(self.watch([dict(runner_id=123) | self.success], 'hosted', 'owner'), 'hosted')

    def test_no_second_fallback(self):
        self.assertTrue(self.watch([{}, {}, {}, dict(runner_id=9) | self.success], 'hosted'))
        self.assertFalse(self.cancels)
        with self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
            self.watch([dict(runner_id=9), dict(runner_id=10) | self.success], 'hosted')

    def test_initial_visibility_only(self):
        self.assertTrue(self.watch([404, 404, self.mac | self.success]))
        for states in [[404] * 7, [403], [self.mac, 404], [{}, {}, 404]]:
            with self.assertRaises(HTTPError):
                self.watch(states)
        with self.assertRaisesRegex(RuntimeError, 'Candidate failed'):
            self.watch([404, self.mac | dict(status='completed', conclusion='failure')])

    def test_dispatch_source(self):
        env = dict(GITHUB_SHA='abc', GITHUB_REF_NAME='main')
        data = dict(id=12, run_attempt=1, event='workflow_dispatch',
                    path='.github/workflows/rn-sdk-release.yml', head_sha='abc',
                    head_repository=dict(full_name=route.REPO, id=1306396623), head_branch='main',
                    repository=dict(id=1306396623), triggering_actor=dict(login='github-actions[bot]'),
                    actor=dict(login='github-actions[bot]'))
        route.verify_source(data, 12, env)
        for key in data:
            with self.subTest(field=key), self.assertRaises(RuntimeError):
                route.verify_source(data | {key: dict(full_name='fork', login='other', id=27)}, 12, env)

    def test_build_235_visibility_and_binding(self):
        # Recorded attempt and job identities. The Jobs response at 16:09:02.434Z
        # wasn't retained. Replay alternative partial reads, not a guessed trace.
        run = 51812149070
        sha = '8e98ce9cd877e33cf4d2e31a178bbd267d81ba39'
        child_run = dict(id=run, run_attempt=1, event='workflow_dispatch', status='in_progress',
                      path='.github/workflows/rn-sdk-release.yml', head_sha=sha, head_branch='v2.10.2',
                      head_repository=dict(full_name=route.REPO, id=1306396623),
                      repository=dict(id=1306396623), triggering_actor=dict(login='github-actions[bot]'),
                      actor=dict(login='github-actions[bot]'))
        guard = dict(id=160179423967, run_id=run, run_attempt=1, head_sha=sha, name='rn / source / verify',
                     runner_id=1000032166, created_at='2026-12-25T16:08:53Z', **self.success)
        queued = dict(id=160179484434, run_id=run, run_attempt=1, head_sha=sha, name='rn / hosted owner',
                      created_at='2026-12-25T16:09:02Z', status='queued', runner_id=0,
                      runner_name=None, steps=[], html_url='job', conclusion=None)
        pending = queued | dict(id=160179486509, name='rn / standalone')
        assigned = queued | dict(runner_id=1000032169, runner_name='GitHub Actions 1000032169',
                                 runner_group_name='GitHub Actions', labels=['macos-15'])
        done = [guard, assigned | self.success, pending | dict(status='completed', conclusion='skipped')]

        def replay(*frames, changes=None):
            clock = [0]
            it = iter(frames)

            def request(path, body=None):
                self.assertIsNone(body)
                if path == f'runs/{run}':
                    return child_run | (changes or {})
                self.assertEqual(path, f'runs/{run}/attempts/1/jobs?per_page=100')
                jobs = next(it)
                return jobs if isinstance(jobs, dict) else dict(jobs=jobs, total_count=len(jobs))

            with redirect_stdout(StringIO()):
                return route.watch(run, 'owner', 'hosted', sha, request, lambda: clock[0],
                                   lambda s: clock.__setitem__(0, clock[0]+s), ref='v2.10.2')

        for frame in [[], [guard], [queued], [guard, queued, pending],
                      [guard | dict(status='in_progress', conclusion=None), queued],
                      dict(total_count=5, jobs=[guard, queued])]:
            self.assertEqual(replay(frame, done), 'hosted')
        for frame in [[guard, guard, queued], [assigned | dict(runner_group_name='Default')],
                      [guard, assigned | dict(labels=['self-hosted'])], [guard, queued, queued | dict(id=1)],
                      [guard, queued, pending | dict(runner_id=9)], [guard, queued | dict(run_attempt=2)],
                      [guard, queued | dict(head_sha='other')], [guard, queued | dict(name='rn / hosted g1')],
                      [guard | dict(conclusion='failure'), queued], [guard, assigned | dict(status='completed', conclusion='failure')],
                      [assigned | self.success], dict(total_count=101, jobs=[guard, queued])]:
            with self.assertRaises(RuntimeError):
                replay(frame, done)
        for changes in [dict(status='completed'), dict(head_sha='other'), dict(run_attempt=2), dict(head_branch='main')]:
            with self.assertRaises(RuntimeError):
                replay([queued], done, changes=changes)
        with self.assertRaises(RuntimeError):
            replay([guard | dict(id=3)], done)
        with self.assertRaises(RuntimeError):
            replay([queued | dict(id=4)], done)
        with self.assertRaisesRegex(RuntimeError, 'Incomplete'):
            replay(*([[queued]] * 26), done)

    def test_controller_blocks_non_main_local_dispatch_and_allows_targeted_03_and_hosted(self):
        sha = 'a' * 40
        other = 'b' * 40
        base_env = dict(
            GITHUB_REPOSITORY=route.REPO, GITHUB_RUN_ATTEMPT='1', GITHUB_EVENT_NAME='workflow_dispatch',
            GITHUB_SHA=sha, GITHUB_REF='refs/heads/main', GITHUB_REF_NAME='main',
            GITHUB_REF_PROTECTED='true', GITHUB_WORKFLOW_SHA=sha, CONTROL_SHA=sha,
            CONTROL_REF=f'{route.REPO}/.github/workflows/sdk-route.yml@refs/heads/main',
            GITHUB_WORKFLOW_REF=f'{route.REPO}/.github/workflows/sdk-preview-release.yml@refs/heads/main',
            GITHUB_RUN_ID='99', ROLE='protocol', POLICY='03', BUILD='12', CADENCE='NIGHTLY', PREVIEW='false',
        )

        def commits(main_sha=sha, ref_sha=sha):
            def req(path, body=None, *, actions=True):
                self.assertFalse(actions)
                if path == 'commits/refs/heads/main':
                    return {'sha': main_sha}
                return {'sha': ref_sha}
            return req

        route.verify_controller(base_env, 'protocol', '03', request=commits())
        # Non-publish main validation works even while main has protected=false, as long as live main == sha == control.
        route.verify_controller(base_env | dict(GITHUB_REF_PROTECTED='false'), 'protocol', '03', request=commits())
        route.verify_controller(base_env | dict(GITHUB_REF_PROTECTED='false'), 'web', '02', request=commits())
        # Non-main branch is allowed ONLY when target is hosted.
        feature_env = base_env | dict(
            GITHUB_REF='refs/heads/feature', GITHUB_REF_NAME='feature', GITHUB_REF_PROTECTED='false',
            GITHUB_WORKFLOW_REF=f'{route.REPO}/.github/workflows/sdk-preview-release.yml@refs/heads/feature')
        route.verify_controller(feature_env, 'protocol', 'hosted', request=commits(main_sha=other, ref_sha=sha))
        # Non-main, unprotected tag, drifted main, wrong control SHA, or wrong workflow ref must fail closed for local.
        tag_env = base_env | dict(
            GITHUB_REF='refs/tags/v2.11.0', GITHUB_REF_NAME='v2.11.0',
            GITHUB_WORKFLOW_REF=f'{route.REPO}/.github/workflows/sdk-preview-release.yml@refs/tags/v2.11.0')
        for bad_env, m_sha, r_sha in (
            (feature_env, other, sha),
            (feature_env, sha, sha),
            (tag_env | dict(GITHUB_REF_PROTECTED='false'), sha, sha),
            (base_env | dict(GITHUB_REF_PROTECTED='false', CONTROL_SHA=other), sha, sha),
            (base_env | dict(GITHUB_REF_PROTECTED='false', GITHUB_WORKFLOW_SHA=other), sha, sha),
            (base_env | dict(GITHUB_REF_PROTECTED='false'), other, sha),
            (base_env | dict(CONTROL_SHA=other), sha, sha),
            (base_env | dict(GITHUB_WORKFLOW_SHA=other), sha, sha),
            (base_env, other, sha),
            (tag_env, sha, other),
            (base_env | dict(GITHUB_WORKFLOW_REF=f'{route.REPO}/.github/workflows/rn-sdk-release.yml@refs/heads/main'), sha, sha),
        ):
            with self.assertRaises(ValueError):
                route.verify_controller(bad_env, 'protocol', '03', request=commits(main_sha=m_sha, ref_sha=r_sha))

        # 03 targeted selection accepts runner 666 with mac-ci-arm64-03 and rejects runner 490.
        gin03 = self.gin | dict(labels=[*self.gin['labels'], 'mac-ci-arm64-03'])
        mac02 = self.mac | dict(labels=[*self.mac['labels'], 'axiom-delivery-490'])
        self.assertEqual(route.assigned_runner(gin03, 'local', 'protocol', '03')[0], 666)
        with self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
            route.assigned_runner(mac02, 'local', 'protocol', '03')
        # Failure after assignment (e.g. 02 failing 12 GiB capacity) never cancels or re-dispatches.
        dispatches = []
        def fail_after_assign(path, body=None, *, actions=True):
            if not actions:
                return {'sha': sha}
            if path.endswith('/dispatches'):
                dispatches.append(body)
                return {'workflow_run_id': 77}
            if path == 'runs/77':
                return dict(id=77, run_attempt=1, event='workflow_dispatch', status='in_progress',
                            path='.github/workflows/rn-sdk-release.yml', head_sha=sha, head_branch='main',
                            head_repository=dict(full_name=route.REPO, id=1306396623),
                            repository=dict(id=1306396623),
                            triggering_actor=dict(login='github-actions[bot]'),
                            actor=dict(login='github-actions[bot]'))
            guard = dict(id=9, name='rn / source / verify', run_id=77, run_attempt=1, head_sha=sha,
                         status='completed', conclusion='success')
            failed = dict(self.mac, id=10, name='rn / local protocol', run_id=77, run_attempt=1,
                          head_sha=sha, html_url='job', created_at='1970-01-01T00:00:00Z',
                          status='completed', conclusion='failure', steps=[{'name': 'capacity', 'status': 'completed'}])
            return dict(total_count=2, jobs=[guard, failed])
        with redirect_stdout(StringIO()), self.assertRaisesRegex(RuntimeError, 'Candidate failed: failure'):
            route.route(base_env | dict(POLICY='local-first'), request=fail_after_assign)
        self.assertEqual(len(dispatches), 1)
