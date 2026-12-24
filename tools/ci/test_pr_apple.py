from contextlib import redirect_stdout
from importlib.util import module_from_spec, spec_from_file_location
from io import StringIO
from pathlib import Path
from unittest import TestCase
from urllib.error import HTTPError

spec = spec_from_file_location('route', Path(__file__).resolve().parents[2]/'.github/routing/pr_apple.py')
route = module_from_spec(spec)
spec.loader.exec_module(route)


class QueueTests(TestCase):
    def watch(self, states, lane='local', role='ios-arm64'):
        self.cancels = []
        clock = [295]
        base = dict(name=f'{lane} {role}', run_id=12, run_attempt=1, head_sha='abc', html_url='job',
                    status='queued', conclusion=None, created_at='1970-01-01T00:00:00Z',
                    runner_name=None, runner_id=0)
        def request(path, body=None):
            if body is not None:
                self.assertEqual(path, 'runs/12/cancel')
                self.cancels.append(clock[0])
                return {}
            state = states.pop(0)
            if isinstance(state, int):
                raise HTTPError(path, state, 'API error', {}, None)
            return {'jobs': [{**base, **state}]}
        with redirect_stdout(StringIO()):
            return route.watch(12, role, lane, 'abc', request, lambda: clock[0],
                               lambda delay: clock.__setitem__(0, clock[0] + delay))

    mac = dict(runner_id=999, runner_name='axiom-pr-vm-01', runner_group_name='axiom-pr-isolated')
    win = dict(runner_id=464, runner_name='windows-ci-01', runner_group_name='windows-build-signing')
    success = dict(status='completed', conclusion='success')
    cancelled = dict(status='completed', conclusion='cancelled')

    def test_confirmed_unassigned_cancellation_only(self):
        self.assertFalse(self.watch([{}, {}, {}, self.cancelled]))
        self.assertEqual(self.cancels, [300])
        with self.assertRaisesRegex(RuntimeError, 'Unconfirmed'):
            self.watch([{} for _ in range(25)])

    def test_assigned_at_deadline(self):
        for role in route.ROLES:
            host = self.mac
            self.assertTrue(self.watch([{}, host, host | self.success], role=role))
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

    def test_wrong_assignment_and_revision(self):
        for state in [self.win, self.mac | dict(runner_id=490), self.mac | dict(runner_group_name='Default'),
                      self.mac | dict(runner_name='mac-ci-arm64-02'), dict(head_sha='bad'), dict(run_id=13), dict(run_attempt=2)]:
            with self.assertRaises(RuntimeError):
                self.watch([state])
            self.assertFalse(self.cancels)

    def test_partial_assignment_or_identity_change_blocks_fallback(self):
        with self.assertRaises(RuntimeError):
            self.watch([dict(runner_name='axiom-pr-vm-01'), {}, self.cancelled])
        self.assertFalse(self.cancels)
        with self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
            self.watch([self.mac, self.mac | self.success | dict(runner_id=1000)])

    def test_isolation_required(self):
        workflows = Path(__file__).resolve().parents[2] / '.github/workflows'
        for name in ('check', 'controller', 'local'):
            text = (workflows / f'pr-apple-{name}.yml').read_text()
            self.assertIn("vars.AXIOM_APPLE_POOL == 'isolated-v1'", text)
            self.assertIn('vars.AXIOM_APPLE_REVIEW', text)
            self.assertNotIn('mac-ci-arm64-02', text)
        self.assertIn('group: axiom-pr-isolated', text)
        self.assertNotIn('group: Default', text)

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
                    path='.github/workflows/pr-apple-local.yml', head_sha='abc',
                    head_repository=dict(full_name=route.REPO), head_branch='main',
                    actor=dict(login='github-actions[bot]'))
        route.verify_source(data, 12, env)
        for key in data:
            with self.subTest(field=key), self.assertRaises(RuntimeError):
                route.verify_source(data | {key: dict(full_name='fork', login='other')}, 12, env)

    def test_authorization(self):
        repo = dict(full_name=route.REPO)
        actor = dict(login='luckievan')
        source = dict(head_sha='h', path='.github/workflows/pr-gate.yml', event='pull_request',
                      status='in_progress', run_attempt=1, head_repository=repo,
                      actor=actor, triggering_actor=actor)
        pr = dict(head=dict(repo=repo, sha='h'), base=dict(repo=repo, sha='b', ref='main'),
                  state='open', user=actor)
        parents = [dict(sha='b'), dict(sha='h')]
        route.validate(source, pr, parents, 'b', 'b:h')
        for invalid in [dict(actor=dict(login='stranger')), dict(head_repository=dict(full_name='fork')),
                        dict(head_sha='stale'), dict(path='custom.yml'), dict(run_attempt=2),
                        dict(status='completed'), dict(event='push')]:
            with self.assertRaises(ValueError):
                route.validate(source | invalid, pr, parents, 'b', 'b:h')
        for review in ['', 'other:h', 'b:old']:
            with self.assertRaises(ValueError):
                route.validate(source, pr, parents, 'b', review)
        with self.assertRaises(ValueError):
            route.validate(source, pr, parents[::-1], 'b', 'b:h')
