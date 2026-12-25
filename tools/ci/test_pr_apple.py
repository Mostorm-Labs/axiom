from contextlib import redirect_stdout
from importlib.util import module_from_spec, spec_from_file_location
from io import StringIO
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch
from urllib.error import HTTPError

spec = spec_from_file_location('route', Path(__file__).resolve().parents[2]/'.github/routing/pr_apple.py')
route = module_from_spec(spec)
spec.loader.exec_module(route)


class QueueTests(TestCase):
    def setUp(self):
        env = patch.dict(route.os.environ, PR_02_ID='902', PR_03_ID='903')
        env.start()
        self.addCleanup(env.stop)

    def watch(self, states, lane='local', role='ios-arm64'):
        self.cancels = []
        clock = [295]
        base = dict(name=f'{lane} {role}', run_id=12, run_attempt=1, head_sha='abc', html_url='job',
                    status='queued', conclusion=None, created_at='1970-01-01T00:00:00Z',
                    id=1, steps=[], runner_group_id=None, runner_group_name=None, runner_name=None, runner_id=0)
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

    mac = dict(runner_id=903, runner_group_id=9, labels=sorted(route.PR_LABELS), runner_name='axiom-pr-03', runner_group_name='axiom-pr-isolated')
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
            self.watch([dict(runner_name='mac-ci-arm64-03-Gin'), {}, self.cancelled])
        self.assertFalse(self.cancels)
        with self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
            self.watch([self.mac, self.mac | self.success | dict(runner_id=1000)])

    def test_ambiguous_cancellation(self):
        for change in [dict(id=2), dict(runner_id=None), dict(runner_group_id=1), dict(steps=[dict(status='completed')]), dict(runner_id=999)]:
            with self.assertRaises(RuntimeError):
                self.watch([{}, {}, self.cancelled | change])

    def test_protected_base_required_before_pr_lookup(self):
        for branch in [dict(protected=False), dict(protected=True, commit=dict(sha='other'))]:
            with patch.object(route, 'api', return_value=branch) as api, \
                    patch.dict(route.os.environ, GITHUB_SHA='base'):
                with self.assertRaisesRegex(ValueError, 'Unprotected or changed main'):
                    route.snapshot(1)
                api.assert_called_once_with('branches/main', actions=False)

    def test_worker_proof_precedes_reviewed_checkout(self):
        job = dict(self.mac, run_id=12, run_attempt=1, head_sha='abc',
                   name='local mac_host', status='in_progress')
        for change in [{}, dict(runner_id=490), dict(runner_id=999), dict(runner_id=None),
                       dict(runner_group_name='Default'), dict(runner_group_id=1), dict(labels=['self-hosted','macOS','ARM64','axiom-delivery-490']), dict(status='queued'), dict(run_attempt=2)]:
            with patch.object(route, 'api', return_value={'jobs': [job | change]}):
                if change:
                    with self.assertRaises(ValueError):
                        route.verify_assignment(12, 'mac_host', 'abc')
                else:
                    route.verify_assignment(12, 'mac_host', 'abc')

    def test_dispatch_rejects_duplicate_or_truncated_controllers(self):
        run = dict(display_title='Apple request 5', id=10)
        with patch.dict(route.os.environ, GITHUB_SHA='base', GITHUB_RUN_ID='10'):
            for runs, count in [([run], 1), ([run, run | dict(id=11)], 2), ([run], 2), ([], 0)]:
                with patch.object(route, 'api', return_value=dict(workflow_runs=runs, total_count=count)):
                    if len(runs) == count == 1:
                        route.unique_controller(5)
                    else:
                        with self.assertRaises(ValueError):
                            route.unique_controller(5)

    def test_cancel_crosses_assignment(self):
        # First observation at 295s, cancellation at 300s, assignment visible only later.
        for evidence in [self.mac, dict(status='in_progress'), dict(steps=[dict(status='completed')])]:
            with self.assertRaises(RuntimeError):
                self.watch([{}, {}, evidence, self.cancelled])
            self.assertEqual(self.cancels, [300])

    def test_original_main_registrations_cannot_run_pr(self):
        # 51712609223 main on 03 and 51698550239 delivery on 02.
        for runner, name, labels in [(666, 'mac-ci-arm64-03-Gin', []),
                                     (490, 'mac-ci-arm64-02', ['axiom-delivery-490'])]:
            old = dict(runner_id=runner, runner_name=name, runner_group_id=1,
                       runner_group_name='default', labels=['self-hosted', 'macOS', 'ARM64', *labels])
            with self.assertRaisesRegex(RuntimeError, 'Wrong runner'):
                self.watch([old | self.success])
            self.assertFalse(self.cancels)

    def test_isolation_required(self):
        workflows = Path(__file__).resolve().parents[2] / '.github/workflows'
        for name in ('check', 'controller', 'local'):
            text = (workflows / f'pr-apple-{name}.yml').read_text()
            self.assertIn("vars.AXIOM_APPLE_POOL == 'isolated-dual-v1'", text)
            self.assertIn('vars.AXIOM_APPLE_REVIEW', text)
            self.assertNotIn('mac-ci-arm64-02', text)
        self.assertIn('group: axiom-pr-isolated', text)
        self.assertNotIn('group: Default', text)
        self.assertIn('["self-hosted","macOS","ARM64","axiom-pr-apple"]', text)
        self.assertLess(text.index('MODE: verify'), text.index('ref: ${{ inputs.merge }}'))
        for name in ('main-local-mac', 'sdk-preview-release', 'rn-sdk-release'):
            self.assertNotIn('axiom-pr-apple', (workflows / f'{name}.yml').read_text())

    def test_either_isolated_registration_and_mismatches(self):
        other = self.mac | dict(runner_id=902, runner_name='axiom-pr-02')
        for host in (other, self.mac):
            self.assertTrue(self.watch([host | self.success]))
        for wrong in [other | dict(runner_id=903), self.mac | dict(runner_id=666)]:
            with self.assertRaises(RuntimeError):
                self.watch([wrong | self.success])
        with patch.dict(route.os.environ, PR_POLICY='02'):
            self.assertTrue(route.expected_mac(other))
            self.assertFalse(route.expected_mac(self.mac))
        with patch.dict(route.os.environ, PR_02_ID='903'):
            self.assertFalse(route.expected_mac(self.mac))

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
