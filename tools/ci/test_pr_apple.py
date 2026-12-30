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
                             (['docs/readme.md'], None), (['tools/ci/headless_native.py'], []),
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

    def test_headless_sandbox_allows_loopback_and_denies_chrome_and_launchservices(self):
        import os
        import shutil
        import subprocess
        import sys
        import tempfile

        if sys.platform != 'darwin':
            self.skipTest('macOS sandbox required')
        routing = Path(__file__).resolve().parents[2] / '.github/routing'
        sandbox_text = (routing / 'pr-sandbox.sh').read_text()
        self.assertNotIn('Google Chrome.app', sandbox_text)
        self.assertIn('com.apple.coreservices.launchservicesd', (routing / 'pr-build.sb').read_text())
        with tempfile.TemporaryDirectory(dir='/private/tmp') as directory:
            root = Path(directory)
            tree = root / 'tree'
            tree.mkdir()
            web_stage = root / 'web99'
            web_stage.mkdir()
            (web_stage / 'w5-browser-in.json').write_text('{"format":"axiom-w5-browser-capture-v1"}')
            for name in ('pr-build.sb', 'pr-sandbox.sh', 'apple-tools.sh'):
                shutil.copyfile(routing / name, root / name)
            (root / 'pr-build.sh').write_text('''set -eu
test -f out/mcp-sdk/w5-browser-in.json
test "$W5_BROWSER_IN" = "1:sha256:a:b"
python3 - <<'PY'
import socket
s = socket.socket()
s.bind(('127.0.0.1', 0))
s.listen(1)
c = socket.create_connection(('127.0.0.1', s.getsockname()[1]), timeout=5)
a, _ = s.accept()
c.sendall(b'ok')
assert a.recv(2) == b'ok'
c.close(); a.close(); s.close()
PY
if [ -e "/Applications/Google Chrome.app/Contents/Info.plist" ]; then
  if cat "/Applications/Google Chrome.app/Contents/Info.plist" >/dev/null 2>&1; then exit 1; fi
fi
''')
            env = dict(os.environ, AXIOM_MAIN_PYTHON=sys.executable, GITHUB_WORKSPACE=str(root),
                       WEB_RECEIPT='1:merge:1:' + 'a' * 64, WEB_IDENTITY='2:' + 'b' * 64 + ':' + 'c' * 40,
                       W5_BROWSER_IN='1:sha256:a:b', BUNDLE_IDENTITY='{}')
            for key in ('GITHUB_ACTIONS GITHUB_EVENT_NAME GITHUB_WORKFLOW_REF GITHUB_RUN_ID '
                        'GITHUB_RUN_ATTEMPT RUNNER_NAME ROLE MERGE AXIOM_BUILD_NUMBER '
                        'AXIOM_APPLE_PHYSICAL_EXECUTION AXIOM_EVIDENCE_SOURCE_COMMIT').split():
                env[key] = '99' if key == 'GITHUB_RUN_ID' else ('bundle' if key == 'ROLE' else 'test')
            subprocess.run(['/bin/bash', root / 'pr-sandbox.sh'], cwd=tree, env=env, check=True)


class BundleTests(TestCase):
    @classmethod
    def setUpClass(cls):
        with patch("sys.path", sys.path.copy()):
            sys.path.insert(0, str(Path(route.__file__).parent))
            import pr_bundle
            cls.bundle = pr_bundle

    def test_worker_uses_probed_ca_before_sandbox(self):
        root = Path(route.__file__).resolve().parents[1]
        workflow = (root / 'workflows/pr-apple-local.yml').read_text()
        step = workflow.split('      - id: bundle\n', 1)[1].split('\n      - ', 1)[0]
        self.assertIn('          SSL_CERT_FILE: /etc/ssl/cert.pem\n', step)
        self.assertEqual(step.count('SSL_CERT_FILE'), 1)
        self.assertIn('"$AXIOM_MAIN_PYTHON" -I guard/.github/routing/pr_bundle.py', step)
        self.assertIn('ssl.create_default_context(cafile="/etc/ssl/cert.pem")',
                      (root / 'routing/main-mac-python.cjs').read_text())
        self.assertIn('SSL_CERT_FILE=/etc/ssl/cert.pem ', (root / 'routing/pr-sandbox.sh').read_text())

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

    def test_headless_bundle_packet_and_linux_reopen_proof(self):
        import hashlib
        import io
        import json
        import subprocess
        import tempfile
        import zipfile

        merge = 'm' * 40
        base = 'b' * 40
        head = 'h' * 40
        web_bytes = b'verified-web-sdk-zip'
        web_digest = hashlib.sha256(web_bytes).hexdigest()
        web_stream = io.BytesIO()
        with zipfile.ZipFile(web_stream, 'w') as z:
            z.writestr('axiom-sdk-js.zip', web_bytes)
        web_raw = web_stream.getvalue()
        web_outer = hashlib.sha256(web_raw).hexdigest()
        browser_in_inner = 'e' * 64
        browser_in = f"71:sha256:{'f'*64}:{browser_in_inner}"
        with tempfile.TemporaryDirectory() as tmp:
            workspace = Path(tmp)
            def git(*args):
                return subprocess.check_output(['git', '-C', str(workspace), *args], text=True).strip()
            git('init', '-q')
            (workspace / 'f').write_text('ok')
            git('add', 'f')
            git('-c', 'user.name=t', '-c', 'user.email=t@e', '-c', 'commit.gpgsign=false', 'commit', '-qm', 'init')
            actual_sha = git('rev-parse', 'HEAD')
            tree = git('rev-parse', 'HEAD^{tree}')
            merge = actual_sha
            web_receipt = f"1:{merge}:1:{web_digest}"
            web_identity = f"55:{web_outer}:{tree}"
            roles = sorted(['macos-arm64', *self.bundle.mac_consumers.ALL])
            identity = dict(child=31, job=32, parent=1, proxy=2, attempt=1, runner=666,
                            base=base, head=head, merge=merge, tree=tree, roles=roles)
            browser_out_obj = dict(format='axiom-w5-browser-native-v1', parent=1, child=31,
                                   merge=merge, tree=tree, webReceipt=web_receipt,
                                   inputSha256=browser_in_inner, checkpoint={'ok': True})
            browser_out_json = json.dumps(browser_out_obj, sort_keys=True)
            browser_out_sha = hashlib.sha256(browser_out_json.encode('utf-8')).hexdigest()
            handoff = dict(web=web_receipt, web_identity=web_identity, browser_in=browser_in,
                           browser_out_sha256=browser_out_sha, browser_out_json=browser_out_json)
            receipt = dict(run='31', parent=1, merge=merge, attempt=1, tree=tree, executor='mac',
                           passed=sorted(self.bundle.mac_consumers.ALL))
            native = dict(format='axiom-ci-native-verification-v1', target='macos-arm64',
                          source_revision=merge, tree=tree, run_id='31', qualification='NOT_QUALIFIED',
                          run_attempt='1', files={'lib/axiom': 'a' * 64},
                          apple=dict(arch='arm64', configuration='Release'))
            payload = dict(identity=identity, handoff=handoff, **{'macos-arm64': native},
                           **{r: receipt for r in self.bundle.mac_consumers.ALL})
            body = json.dumps(payload).encode()
            stream = io.BytesIO()
            with zipfile.ZipFile(stream, 'w') as archive:
                archive.writestr('bundle.json', body)
            raw = stream.getvalue()
            item = dict(id=8, expired=False, size_in_bytes=len(raw), workflow_run=dict(id=31, head_sha=base),
                        name='apple-proof-31-' + hashlib.sha256(body).hexdigest(),
                        digest='sha256:' + hashlib.sha256(raw).hexdigest())
            proof = self.bundle.packet(item, raw, identity)
            self.assertEqual(proof['browser_out_sha256'], browser_out_sha)
            self.assertNotIn('browser_out_json', proof)
            # Tampered browser_out digest must fail closed.
            bad_handoff = handoff | {'browser_out_sha256': '0' * 64}
            bad_body = json.dumps(payload | {'handoff': bad_handoff}).encode()
            bad_stream = io.BytesIO()
            with zipfile.ZipFile(bad_stream, 'w') as archive:
                archive.writestr('bundle.json', bad_body)
            bad_raw = bad_stream.getvalue()
            bad_item = dict(item, size_in_bytes=len(bad_raw),
                            name='apple-proof-31-' + hashlib.sha256(bad_body).hexdigest(),
                            digest='sha256:' + hashlib.sha256(bad_raw).hexdigest())
            with self.assertRaises(ValueError):
                self.bundle.packet(bad_item, bad_raw, identity)

            web_item = dict(id=55, expired=False, size_in_bytes=len(web_raw),
                            workflow_run=dict(id=1, head_sha=head),
                            name=f"ci-sdk-web-mcp-1-1-{merge}-{tree}-{web_digest}",
                            digest='sha256:' + web_outer)
            def fake_get(path):
                if path == 'runs/1':
                    return dict(status='in_progress', run_attempt=1, head_sha=head, event='pull_request',
                                path='.github/workflows/pr-gate.yml', head_repository=dict(full_name=route.REPO))
                if path == 'git/ref/heads/main':
                    return dict(object=dict(sha=base))
                if path == 'git/ref/pull/9/merge':
                    return dict(object=dict(sha=merge))
                if path == 'runs/1/artifacts?per_page=100':
                    return dict(total_count=1, artifacts=[web_item])
                if path == 'artifacts/55/zip':
                    return web_raw
                if path == 'runs/31/artifacts?per_page=100':
                    return dict(total_count=1, artifacts=[item])
                if path == 'artifacts/8/zip':
                    return raw
                raise AssertionError(path)

            def fake_install(archive, producer, root):
                self.assertEqual(producer, '1')
                self.assertEqual(archive.read_bytes(), web_bytes)
                (root / 'packages/axiom-mcp/node_modules/@mostorm/axiom').mkdir(parents=True, exist_ok=True)

            def fake_node(argv, cwd, env):
                self.assertEqual(env['AXIOM_W5_BROWSER_STAGE'], 'reopen')
                self.assertEqual(Path(env['AXIOM_W5_BROWSER_OUT']).read_text(), browser_out_json)
                for secret_key in ('GH_TOKEN', 'GITHUB_TOKEN', 'GITHUB_OUTPUT', 'GITHUB_ENV',
                                   'GITHUB_PATH', 'GITHUB_STEP_SUMMARY', 'ACTIONS_RUNTIME_TOKEN'):
                    self.assertNotIn(secret_key, env)
                (cwd / 'out/reopen.tap').write_text('# pass 1\n# fail 0\n# skipped 0\n# cancelled 0\n# todo 0\n')
                (cwd / 'out/reopen.counts').write_text(json.dumps({'packages/axiom-mcp/test/headless-browser.test.mjs': 1}))

            reopen_env = dict(RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux', RUNNER_ARCH='X64',
                              GITHUB_EVENT_NAME='pull_request', GITHUB_RUN_ATTEMPT='1', GITHUB_RUN_ID='1',
                              GITHUB_SHA=merge, GITHUB_REF='refs/pull/9/merge',
                              PARENT='1', BASE=base, HEAD=head, MERGE=merge,
                              EVIDENCE=json.dumps(proof), WORKSPACE=str(workspace),
                              AXIOM_W5_CHROME='/usr/bin/google-chrome', REVIEW=f'{base}:{head}',
                              GH_TOKEN='secret-gh', GITHUB_TOKEN='secret-gt', GITHUB_OUTPUT='/tmp/out',
                              GITHUB_ENV='/tmp/env', GITHUB_PATH='/tmp/path',
                              GITHUB_STEP_SUMMARY='/tmp/sum', ACTIONS_RUNTIME_TOKEN='secret-art')
            bp = self.bundle.reopen(reopen_env, get=fake_get, run_node=fake_node, install_fn=fake_install)
            self.assertEqual(bp, ':'.join(('1', '31', merge, tree, web_digest, browser_in_inner, browser_out_sha, 'linux-chrome')))
            # Wrong host / tampered evidence / failed TAP must reject.
            for bad_env in (dict(RUNNER_OS='macOS'), dict(EVIDENCE=json.dumps(proof | {'browser_out_sha256': '0'*64}))):
                with self.assertRaises(ValueError):
                    self.bundle.reopen(reopen_env | bad_env, get=fake_get, run_node=fake_node, install_fn=fake_install)


class RequestedEventTests(TestCase):
    def test_only_pr_detail_get_uses_merge_contract(self):
        with patch.dict(route.os.environ, GH_TOKEN='fixture'), patch.object(route.urllib.request, 'urlopen') as send:
            send.return_value.__enter__.return_value.read.return_value = b'{}'
            for path, body, actions, expected in [
                    ('pulls/317', None, False, '2022-11-28'),
                    ('pulls/317/files?per_page=100&page=1', None, False, '2026-03-10'),
                    ('pulls/317', {}, False, '2026-03-10'),
                    ('commits/refs/pull/317/merge', None, False, '2026-03-10'),
                    ('runs/123', None, True, '2026-03-10'),
                    ('workflows/pr-apple-local.yml/dispatches', {}, True, '2026-03-10')]:
                send.reset_mock()
                route.api(path, body, actions=actions)
                self.assertEqual(send.call_count, 1)
                request = send.call_args.args[0]
                self.assertEqual(request.get_header('X-github-api-version'), expected)
                self.assertEqual(request.get_method(), 'GET' if body is None else 'POST')

    def test_requested_only_wakes_read_only_planner(self):
        import re
        text = (Path(route.__file__).parents[1] / 'workflows/pr-apple-controller.yml').read_text()
        plan, dispatch = text.split('\n  route:')
        self.assertEqual(set(re.findall(r'github.event.workflow_run\.(\w+)', plan)), {'id'})
        self.assertNotIn('actions: write', plan)
        self.assertIn('ref: ${{ github.sha }}', plan)
        self.assertIn("needs.plan.result == 'success'", dispatch)
        self.assertIn("needs.plan.outputs.roles != ''", dispatch)

    def test_346_decision(self):
        hosted = dict(name='headless / Hosted Mac verification', status='queued')
        proxy = dict(name='headless / Apple request bundle merge adapter', status='in_progress')
        for jobs in ([], [hosted], [hosted, dict(proxy, status='queued')]):
            self.assertIsNone(route.decision(jobs, [], 'merge'))
        for jobs in ([proxy], [proxy, hosted], [hosted, proxy]):
            self.assertEqual(route.decision(jobs, [], 'merge'), ['bundle'])
        for jobs in ([proxy, proxy], [dict(proxy, status='completed', conclusion='cancelled')],
                     [dict(proxy, name=proxy['name'].replace('merge', 'other'))]):
            with self.assertRaises(ValueError):
                route.decision(jobs, [], 'merge')
        self.assertEqual(route.decision([dict(hosted, status='in_progress')], [], 'merge'), [])

    def test_wait_for_expansion(self):
        import tempfile
        hosted = dict(name='headless / Hosted Mac verification', status='queued')
        proxy = dict(name='headless / Apple request bundle merge adapter', status='queued')

        def run(pages, roles, status='queued'):
            def get(path):
                if path == 'runs/11':
                    return dict(status=status, run_attempt=1)
                jobs = pages.pop(0)
                return dict(total_count=len(jobs), jobs=jobs)

            with tempfile.NamedTemporaryFile() as out, patch.dict(route.os.environ, GITHUB_OUTPUT=out.name), \
                    patch.object(route, 'ready_parent'), patch.object(route, 'snapshot', return_value='merge'), \
                    patch.object(route, 'classify_request', return_value=roles), patch.object(route, 'api', get), \
                    patch.object(route.time, 'sleep'):
                route.prepare(11)
                return out.read()

        self.assertEqual(run([], None), b'roles=[]\nmerge=merge\n')
        self.assertEqual(run([[], [hosted], [proxy], [dict(proxy, status='in_progress')]], []),
                         b'roles=["bundle"]\nmerge=merge\n')
        with self.assertRaises(RuntimeError):
            run([[]] * 120, [])
        with self.assertRaises(ValueError):
            run([[]], [], 'completed')

    def parent_fixture(self):
        repo = dict(id=1306396623, full_name=route.REPO)
        actor = dict(id=136231429, login='luckievan')
        base = dict(sha='base', ref='main', repo=repo)
        head = dict(sha='head', ref='fix', repo=repo)
        pr = dict(id=8, number=7, head=head, base=base, state='open', user=actor,
                  merge_commit_sha='merge', changed_files=8)
        source = dict(id=11, repository=repo, head_repository=repo, actor=actor, triggering_actor=actor,
                      workflow_id=464187055, path='.github/workflows/pr-gate.yml', run_attempt=1,
                      event='pull_request', status='in_progress', head_branch='fix', head_sha='head',
                      pull_requests=[pr], display_title='verify #7 main base merge 8 review')
        responses = {'branches/main': dict(commit=base), 'pulls/7': pr, 'git/ref/heads/fix': dict(object=head),
                     'commits/refs/pull/7/merge': dict(sha='merge', parents=[base, head]),
                     'runs/11/attempts/1/jobs?per_page=100': dict(total_count=1, jobs=[
                         dict(name='headless / Apple request bundle merge adapter', status='in_progress')])}

        return pr, source, responses

    def test_reviewed_routes_before_dispatch(self):
        with patch("sys.path", sys.path.copy()):
            sys.path.insert(0, str(Path(route.__file__).parent))
            import pr_bundle
        import tempfile
        from tools.ci import targets
        rotation = ['.github/workflows/sdk-preview-release.yml', '.github/workflows/sdk-execute.yml',
                    'tools/release/tests/release-entry.test.cjs']
        control = ['.github/workflows/mosapi-preflight.yml', rotation[1], 'docs/sdk-version-pr.md',
                   'tools/bootstrap_deps.py', 'tools/release/mosapi_preflight.py',
                   'tools/release/tests/test_mosapi_preflight.py', 'tools/release/tests/test_version_pr.py',
                   'tools/release/version_pr.py']
        apple = ['adapter', 'ios-arm64', 'ios-simulator-arm64', 'macos-arm64']

        class BeforePost(Exception):
            pass

        def exercise(paths, *, extra=None, invalid=None, copies=1, source_change=None):
            pr, source, responses = self.parent_fixture()
            pr['changed_files'] = len(paths)
            source['display_title'] = f'verify #7 main base merge {len(paths)} review'
            source.update(source_change or {})
            responses['runs/11'] = source
            files = [dict(filename=p, status='modified') for p in paths]
            files[0].update(extra or {})
            responses['pulls/7/files?per_page=100&page=1'] = files
            responses['workflows/pr-apple-controller.yml/runs?event=workflow_run&head_sha=base&per_page=100'] = (
                dict(total_count=1, workflow_runs=[dict(id=99, display_title='Apple request 11')]))
            suite = paths == control
            plan = dict(mac='headless' if suite else 'hosted', selected=['headless'] if suite else [],
                        targets=sorted(targets.mac_consumers.ALL) if suite else [], apple_targets=apple)
            roles = targets.bundle_roles(plan)
            self.assertEqual((len(roles), len(','.join(roles))), (14, 157) if suite else (4, 49))
            prefix = 'headless' if suite else 'mac_bundle'
            job = dict(id=42, run_id=11, run_attempt=1, head_sha='head', status='in_progress',
                       name=f"{prefix} / Apple request bundle merge {','.join(roles)}")
            job.update(invalid or {})
            responses['runs/11/attempts/1/jobs?per_page=100'] = dict(total_count=copies, jobs=[job]*copies)

            def get(path, body=None, *, actions=True):
                if body is not None:
                    self.assertEqual(path, f'workflows/{route.WORKFLOW}/dispatches')
                    self.assertEqual(body, dict(ref='main', inputs=dict(parent='11', role='bundle',
                                                                       merge='merge', base='base')))
                    raise BeforePost
                return responses[path]

            with tempfile.NamedTemporaryFile() as out, patch.object(route, 'api', get), patch.object(
                    pr_bundle.route, "api", get), patch.object(route.time, 'sleep'), patch.dict(
                    route.os.environ, PR_POLICY='03', GITHUB_SHA='base', REVIEW='base:head',
                    GITHUB_OUTPUT=out.name, GITHUB_RUN_ID='99', GITHUB_WORKSPACE=str(Path(route.__file__).parents[2])):
                route.prepare(11)
                output = out.read()
                if output == b'roles=[]\nmerge=merge\n':
                    return
                self.assertEqual(output, b'roles=["bundle"]\nmerge=merge\n')
                route.dispatch(11, 'bundle', 'merge')

        for paths in (rotation, control):
            with self.assertRaises(BeforePost):
                exercise(paths)
        for paths in (rotation[:-1], rotation + ['docs/sdk-version-pr.md'], rotation + rotation[:1],
                      rotation[:2] + rotation[:1], ['docs/sdk-version-pr.md']):
            exercise(paths)
        exercise(rotation, extra=dict(status='renamed', previous_filename=rotation[0]))
        exercise(rotation, extra=dict(status='added'))
        for changes in [dict(copies=2), dict(invalid=dict(head_sha='other')), dict(invalid=dict(run_attempt=2)),
                        dict(source_change=dict(run_attempt=2)), dict(source_change=dict(head_repository=dict(id=1))),
                        dict(source_change=dict(head_sha='other')), dict(invalid=dict(run_id=12))]:
            with self.assertRaises(ValueError):
                exercise(rotation, **changes)
        with self.assertRaisesRegex(RuntimeError, 'Missing routing decision'):
            exercise(rotation, copies=0)

    def test_live_parent(self):
        import tempfile
        pr, source, responses = self.parent_fixture()

        def run(*pending, **changes):
            reads = iter([dict(source, status='queued', display_title=''),
                          *(dict(source, **item) for item in pending), dict(source, **changes)])

            def get(path, *, actions=True):
                return next(reads) if path == 'runs/11' else responses[path]

            with tempfile.NamedTemporaryFile() as out, patch.object(route, 'api', get), patch.object(
                    route.time, 'sleep'), patch.object(route, 'classify_request', return_value=[]), patch.dict(
                    route.os.environ, PR_POLICY='03', GITHUB_SHA='base', REVIEW='base:head', GITHUB_OUTPUT=out.name):
                route.prepare(11)
                self.assertEqual(out.read(), b'roles=["bundle"]\nmerge=merge\n')

        run()
        for value in (None, '', 'wrong'):
            with patch.dict(pr, merge_commit_sha=value), self.assertRaises(ValueError):
                run()
        with patch.dict(pr), self.assertRaisesRegex(ValueError, 'Missing PR merge SHA'):
            del pr['merge_commit_sha']
            run()
        for late in [dict(pull_requests=[]), dict(display_title=''), dict(triggering_actor=None)]:
            with self.subTest(late=late):
                run(late)
                with self.assertRaisesRegex(RuntimeError, 'metadata'):
                    run(*([late] * 179))
        for change in [dict(pull_requests=[pr, pr]), dict(pull_requests=[dict(pr, base=dict(sha='wrong'))]),
                       dict(id=12), dict(run_attempt=2), dict(head_sha='other'), dict(event='push'),
                       dict(path='other'), dict(workflow_id=1), dict(status='completed'),
                       dict(display_title='verify #7 main base merge 8 hosted'), dict(actor=dict(id=1)),
                       dict(triggering_actor=dict(id=1)), dict(head_repository=dict(id=1))]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                run(**change)
