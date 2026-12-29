from contextlib import redirect_stdout
from importlib.util import module_from_spec, spec_from_file_location
from io import StringIO
from pathlib import Path
import sys
from unittest import TestCase
from unittest.mock import patch
from urllib.error import HTTPError

spec = spec_from_file_location('route', Path(__file__).resolve().parents[2]/'.github/routing/pr_apple.py')
route = module_from_spec(spec)
spec.loader.exec_module(route)


class QueueTests(TestCase):
    def setUp(self):
        env = patch.dict(route.os.environ, PR_POLICY='local-first')
        env.start()
        self.addCleanup(env.stop)

    def test_reviewed_headless_bundle(self):
        from tools.ci import targets
        suites = targets.mac_consumers.ALL
        roles = ['macos-arm64','ios-arm64','ios-simulator-arm64','adapter']
        plan = dict(mac='headless', selected=['headless','mac_host'], targets=sorted(suites), apple_targets=roles)
        self.assertEqual(targets.bundle_roles(plan), sorted(roles + ['mac_host'] + list(suites)))
        self.assertFalse(targets.bundle_roles(dict(plan, apple_targets=roles[1:])))
        with self.assertRaises(ValueError):
            targets.bundle_roles(dict(plan, targets=sorted(suites - {'w5-browser'})))

    def test_legacy_single_role_classifier_excludes_bundles(self):
        mac = 'sdk/macos/impl.mm'
        headless = 'verification/w5-headless/owner.test.mjs'
        for paths, roles in [([mac], ['macos-arm64']), ([headless], []), ([mac, headless], []),
                             (['docs/readme.md'], []), (['tools/ci/headless_native.py'], []),
                             (['.github/routing/mac-tools.sh'], ['mac_host']),
                             (['sdk/react-native-ios/a'], ['ios-arm64', 'adapter', 'ios-simulator-arm64']),
                             ([mac, 'sdk/react-native-ios/a'], []), (['.github/workflows/pr-mac.yml'], []),
                             ([mac, headless, 'sdk/react-native-ios/a', '.github/routing/mac-tools.sh'], [])]:
            responses = [{'pull_requests': [{'number': 7}]}, {'changed_files': len(paths)},
                         [{'filename': path} for path in paths]]
            with patch.object(route, 'api', side_effect=responses), patch('sys.path', sys.path.copy()), \
                    patch.dict(route.os.environ, GITHUB_WORKSPACE=str(Path(__file__).resolve().parents[2])):
                self.assertEqual(route.classify_request(12), roles, paths)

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
            return {'total_count': 1, 'jobs': [{**base, **state}]}
        with redirect_stdout(StringIO()):
            return route.watch(12, role, lane, 'abc', request, lambda: clock[0],
                               lambda delay: clock.__setitem__(0, clock[0] + delay))

    mac = dict(runner_id=666, runner_group_id=1, labels=sorted(route.PR_LABELS), runner_name='mac-ci-arm64-03-Gin', runner_group_name='default')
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

    def test_approved_base_required_before_pr_lookup(self):
        for branch in [dict(protected=False, commit=dict(sha="base")), dict(protected=True, commit=dict(sha='other'))]:
            with patch.object(route, 'api', return_value=branch) as api, \
                    patch.dict(route.os.environ, GITHUB_SHA='base', REVIEW='stale:head'):
                with self.assertRaisesRegex(ValueError, 'Unapproved or changed main'):
                    route.snapshot(1)
                api.assert_called_once_with('branches/main', actions=False)

    def test_hosted_policy_blocks_spoofed_request_before_dispatch(self):
        for policy in ('hosted', 'unknown', 'auto'):
            with patch.dict(route.os.environ, GITHUB_SHA='base', REVIEW='base:head', PR_POLICY=policy), patch.object(
                    route, 'api', side_effect=[dict(commit=dict(sha='base')),
                                               dict(pull_requests=[dict(number=1)]), {}, dict(sha='1abc')]):
                with self.assertRaisesRegex(ValueError, 'Local policy'):
                    route.snapshot(1)

    def test_worker_proof_precedes_reviewed_checkout(self):
        job = dict(self.mac, run_id=12, run_attempt=1, head_sha='abc',
                   name='local mac_host', status='in_progress')
        for change in [{}, dict(runner_id=490), dict(runner_id=999), dict(runner_id=None),
                       dict(runner_group_name='Default'), dict(runner_group_id=2), dict(labels=['self-hosted','macOS','ARM64','axiom-delivery-490']), dict(status='queued'), dict(run_attempt=2)]:
            with patch.object(route, 'api', return_value={'total_count': 1, 'jobs': [job | change]}):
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

    def test_unprotected_exact_base_reaches_parent_validation(self):
        with patch.dict(route.os.environ, GITHUB_SHA='base', REVIEW='base:head'), patch.object(
                route, 'api', side_effect=[dict(protected=False, commit=dict(sha='base')),
                                           RuntimeError('parent lookup')]):
            with self.assertRaisesRegex(RuntimeError, 'parent lookup'):
                route.snapshot(1)

    def test_isolation_required(self):
        workflows = Path(__file__).resolve().parents[2] / '.github/workflows'
        for name in ('check', 'controller', 'local'):
            text = (workflows / f'pr-apple-{name}.yml').read_text()
            self.assertIn("vars.AXIOM_APPLE_POOL == 'reviewed-existing-v1'", text)
            self.assertIn('vars.AXIOM_APPLE_REVIEW', text)

        self.assertIn('group: Default', text)
        self.assertIn('pr-sandbox.sh', text)
        self.assertIn('["mac-ci-arm64-02","mac-ci-arm64-03-Gin"]', text)
        self.assertIn('::stop-commands::', text)
        self.assertIn('["self-hosted","macOS","ARM64"]', text)
        self.assertLess(text.index('MODE: verify'), text.index('ref: ${{ inputs.merge }}'))
        for name in ('main-local-mac', 'sdk-preview-release', 'rn-sdk-release'):
            self.assertNotIn('axiom-pr-apple', (workflows / f'{name}.yml').read_text())

    def test_either_existing_registration_and_mismatches(self):
        other = self.mac | dict(runner_id=490, runner_name='mac-ci-arm64-02')
        for host in (other, self.mac):
            self.assertTrue(self.watch([host | self.success]))
        for wrong in [other | dict(runner_id=666), self.mac | dict(runner_id=903)]:
            with self.assertRaises(RuntimeError):
                self.watch([wrong | self.success])
        with patch.dict(route.os.environ, PR_POLICY='02'):
            self.assertTrue(route.expected_mac(other | dict(labels=[*route.PR_LABELS, "axiom-delivery-490"])))
            self.assertFalse(route.expected_mac(self.mac))
        with patch.dict(route.os.environ, PR_POLICY='03'):
            self.assertTrue(route.expected_mac(self.mac | dict(labels=[*route.PR_LABELS, 'mac-ci-arm64-03'])))
            self.assertFalse(route.expected_mac(other))
        with patch.dict(route.os.environ, PR_POLICY='hosted'):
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
                    repository=dict(id=1306396623), head_repository=dict(id=1306396623, full_name=route.REPO), head_branch='main',
                    triggering_actor=dict(login='github-actions[bot]'),
                    actor=dict(login='github-actions[bot]'))
        route.verify_source(data, 12, env)
        for key in data:
            with self.subTest(field=key), self.assertRaises(RuntimeError):
                route.verify_source(data | {key: dict(full_name='fork', login='other')}, 12, env)

    def test_authorization(self):
        repo = dict(id=1306396623, full_name=route.REPO)
        actor = dict(id=136231429, login='luckievan')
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


class MacSandboxTests(TestCase):
    def test_reviewed_process_has_no_token_or_sibling_access(self):
        import os
        import shutil
        import subprocess
        import sys
        import tempfile

        if sys.platform != 'darwin':
            self.skipTest('macOS sandbox required')
        routing = Path(__file__).resolve().parents[2] / '.github/routing'
        with tempfile.TemporaryDirectory(dir='/private/tmp') as directory:
            root = Path(directory)
            tree = root / 'tree'
            tree.mkdir()
            for name in ('pr-build.sb', 'pr-sandbox.sh', 'apple-tools.sh'):
                shutil.copyfile(routing / name, root / name)
            (root / 'mock-key').write_text('canary')
            (root / 'pr-build.sh').write_text('''set -eu
test -z "${GH_TOKEN-}${GITHUB_ENV-}${SSH_AUTH_SOCK-}"
echo "$HOME" > home
touch "$TMPDIR/ok"
test "$(command -v git)" = "$HOME/bin/git"
git --version
mkdir "$HOME/role"
test -d "$(HOME="$HOME/role" xcrun --sdk macosx --show-sdk-path)"
if cat ../mock-key >/dev/null 2>&1 || touch ../escape 2>/dev/null; then exit 1; fi
''')
            env = dict(os.environ, AXIOM_MAIN_PYTHON=sys.executable, GH_TOKEN='mock', GITHUB_ENV='mock', SSH_AUTH_SOCK='mock')
            for key in ('GITHUB_ACTIONS GITHUB_EVENT_NAME GITHUB_WORKFLOW_REF GITHUB_RUN_ID '
                        'GITHUB_RUN_ATTEMPT RUNNER_NAME ROLE MERGE AXIOM_BUILD_NUMBER '
                        'AXIOM_APPLE_PHYSICAL_EXECUTION AXIOM_EVIDENCE_SOURCE_COMMIT').split():
                env[key] = 'test'
            subprocess.run(['/bin/bash', root / 'pr-sandbox.sh'], cwd=tree, env=env, check=True)
            self.assertFalse(Path((tree / 'home').read_text().strip()).exists())
            self.assertFalse((root / 'escape').exists())


class BundleTests(TestCase):
    @classmethod
    def setUpClass(cls):
        with patch("sys.path", sys.path.copy()):
            sys.path.insert(0, str(Path(route.__file__).parent))
            import pr_bundle
            cls.bundle = pr_bundle

    def test_packet_is_bound_to_single_child_and_both_digests(self):
        import hashlib
        import io
        import json
        import zipfile
        identity = dict(child=31, job=32, parent=1, proxy=2, attempt=1, runner=666,
                        base="base", head="head", merge="merge", tree="tree", roles=["mac_host"])
        body = json.dumps(dict(identity=identity, mac_host="passed")).encode()
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w") as archive:
            archive.writestr("bundle.json", body)
        raw = stream.getvalue()
        item = dict(id=8, expired=False, size_in_bytes=len(raw), workflow_run=dict(id=31, head_sha="base"),
                    name="apple-proof-31-" + hashlib.sha256(body).hexdigest(),
                    digest="sha256:" + hashlib.sha256(raw).hexdigest())
        self.assertEqual(self.bundle.packet(item, raw, identity)["artifact"], 8)
        for k in identity:
            with self.subTest(k=k), self.assertRaises(ValueError):
                self.bundle.packet(item, raw, identity | {k: "wrong"})
        for wrong in [dict(expired=True), dict(digest="other"), dict(id=0), dict(name="wrong"),
                      dict(workflow_run=dict(id=32, head_sha="base"))]:
            with self.assertRaises(ValueError):
                self.bundle.packet(item | wrong, raw, identity)

    def test_no_fallback_for_uncertain_or_started_worker(self):
        job = dict(run_id=12, run_attempt=1, name="local bundle", head_sha="base", status="completed",
                   runner_id=0, steps=[], conclusion="cancelled")
        run = dict(id=12, status="completed", conclusion="cancelled")
        with patch.object(self.bundle, "request", return_value=(9, ["mac_host"])), \
                patch.object(self.bundle, "child", return_value=run), patch.object(self.bundle.route, "api") as api:
            api.return_value = dict(jobs=[job])
            self.assertIsNone(self.bundle.collect(1, "merge", "base", "hosted"))
            for change in [dict(runner_id=666), dict(runner_name="Mac"), dict(steps=[{}]),
                           dict(status="queued"), dict(run_attempt=2), dict(conclusion="failure")]:
                api.return_value = dict(jobs=[job | change])
                with self.assertRaises(ValueError):
                    self.bundle.collect(1, "merge", "base", "hosted")

    def test_reject_duplicate_child_and_partial_or_replaced_request(self):
        with patch.object(self.bundle.route, "api") as api, patch.dict(route.os.environ, REVIEW="base:head"):
            run = dict(display_title="Apple worker 1 bundle merge")
            api.return_value = dict(total_count=2, workflow_runs=[run, run])
            with self.assertRaises(ValueError):
                self.bundle.child(1, "merge", "base")
            job = dict(name="mac_bundle / Apple request bundle merge macos-arm64,mac_host",
                       run_id=1, run_attempt=1, head_sha="head", status="in_progress", id=2)
            api.return_value = dict(total_count=1, jobs=[job])
            self.assertEqual(self.bundle.request(1, "merge"), (2, ["mac_host","macos-arm64"]))
            for change in [dict(status="cancelled"),dict(head_sha="other"),dict(run_attempt=2),
                           dict(name=job["name"]+",custom")]:
                api.return_value = dict(total_count=1, jobs=[job | change])
                with self.assertRaises(ValueError):
                    self.bundle.request(1, "merge")

    def test_sandbox_role_allowlist_matches_current_noninteractive_targets(self):
        from tools.ci import targets
        self.assertEqual(self.bundle.CHECKS, targets.LOCAL_MAC)
        for task in targets.LOCAL_MAC:
            roles = targets.bundle_roles(dict(mac="single", selected=["macos"],
                                              apple_targets=["macos-arm64"], targets=[task]))
            self.assertEqual(self.bundle.roles(",".join(roles)), sorted(["macos-arm64",task]))
        for task in ["w5-browser","cli-mac","project-cli","managed-session","rn-apple"]:
            self.assertFalse(targets.bundle_roles(dict(mac="hosted", targets=[task])))
        self.assertFalse(targets.bundle_roles(dict(mac="headless",targets=[])))
