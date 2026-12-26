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
        for role, host in [('winrn', self.win), ('apple', self.mac)]:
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
