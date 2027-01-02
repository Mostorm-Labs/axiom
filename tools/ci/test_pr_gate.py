from itertools import combinations
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

from tools.ci.classify import LANES, mac_mode
from tools.ci import apple_build, apple_targets, targets
from tools.ci.pr_mac import ALL, UPLOADS, collect, files, required, verify_files
from tools.ci.pr_gate import JOBS, check
from tools.ci.check_full_decisions import check as check_full
from tools.ci.check_regression import check as check_regression
from tools.ci.check_skia_result import check as check_skia


ROOT = Path(__file__).resolve().parents[2]

ENV = dict(GITHUB_RUN_ID="42", GITHUB_RUN_ATTEMPT="2", GITHUB_SHA="a" * 40)
NATIVE = f"42:{ENV['GITHUB_SHA']}:2"
WEB = f"42:{ENV['GITHUB_SHA']}:1:" + "b" * 64


ARCHIVE = "111:" + "d" * 64 + ":" + "c" * 40
MAC = ["mac_host", "macos", "apple", "headless"]


TREE = "c" * 40
ALL_ROLES = sorted(apple_targets.ALL)


def outcomes(selection, simulator="true", roles=None):
    if roles is None:
        roles = sorted(apple_targets.legacy(selection, simulator == "true"))
    selected = required(selection, simulator, roles)
    steps = {k: {"outcome": "success" if k in selected else "skipped"} for k in ALL}
    for index, k in enumerate(sorted(UPLOADS), 1):
        steps[k + "_upload"] = dict(steps[k], outputs={"artifact-id": str(index)})
    steps["consumer"]["outputs"] = {"proof": NATIVE}
    steps["install"]["outputs"] = {"web": WEB}
    return steps


def combined(selection, simulator="true", reviewed=False, roles=None):
    mode = mac_mode(selection)
    if roles is None:
        roles = sorted(apple_targets.legacy(selection, simulator == "true"))
    plan = dict(mac=mode, simulator=simulator, apple_targets=json.dumps(roles),
                plan=json.dumps({"tree": TREE, "attempt": 1}), reviewed="true" if reviewed else "false")
    needs = {"classify": dict(result="success", outputs=plan)}
    needs.update({job: {"result": "success"} for lane in selection for job in JOBS[lane]})
    if "apple" in selection:
        if not set(roles) & apple_targets.IOS:
            needs["apple"]["result"] = "skipped"
        if "adapter" not in roles:
            needs["apple_adapter"]["result"] = "skipped"
    if {"mcp", "headless", "web_server"}.intersection(selection):
        needs["sdk"]["outputs"] = {"web_receipt": WEB, "web_identity": ARCHIVE, "web_id": "111"}
    if "web_server" in selection:
        if "headless" in selection:
            needs["web_server"] = dict(result="skipped")
        else:
            needs["web_server"]["outputs"] = {"verified": WEB}
    if "rnw" in selection:
        scope = "windows+rnw" if "windows" in selection else "rnw"
        needs["rnw"]["outputs"] = {"verified": NATIVE + ":" + scope}
        if "windows" in selection:
            needs["win_sdk"]["result"] = "skipped"
    if mode != "none" and not reviewed:
        steps = outcomes(selection, simulator, roles)
        outputs = {k: steps[k]["outcome"] for k in UPLOADS | {"darwin"}}
        web = WEB if "headless" in selection else ""
        if web:
            outputs["web_identity"] = ARCHIVE
        outputs["evidence"] = json.dumps(collect(steps, selection, simulator, web, ENV, roles, TREE))
        needs["headless" if web else "mac_bundle"] = dict(result="success", outputs=outputs)
    return needs


class GateTests(unittest.TestCase):
    def test_cold_pr_jobs_have_bounded_headroom_and_cannot_time_out_green(self):
        # Successful hosted runs through #475, p95 seconds (nearest rank).
        for workflow, samples in {
            "pr-gate": {"target_linux": 247, "protocol_package": 133, "ci": 68, "cli": 74},
            "g0-conformance": {"semantic-seed": 42, "platform-contract": 68},
        }.items():
            text = (ROOT / ".github/workflows" / (workflow + ".yml")).read_text()
            blocks = re.split(r"^  ([\w-]+):$", text.split("\njobs:\n")[1], flags=re.M)
            jobs = dict(zip(blocks[1::2], blocks[2::2]))
            limits = {job: int(match[1]) for job, block in jobs.items()
                      if (match := re.search(r"^    timeout-minutes: (\d+)$", block, re.M))}
            existing = {"g5_windows": 90, "web_server": 15, "admission-fixtures": 5} if workflow == "pr-gate" else {}
            self.assertEqual(set(limits), samples.keys() | existing.keys())
            for job, prior in existing.items():
                self.assertLessEqual(limits[job], prior)
            for job, tail in samples.items():
                self.assertTrue(2 * tail <= limits[job] * 60 <= max(600, 4 * tail), job)
                self.assertNotIn("\n    continue-on-error:", jobs[job])
                lane = job if job in JOBS else "core"
                needs = combined([lane])
                if job == "target_linux":
                    needs[job] = dict(result="success")
                self.assertTrue(check([lane], needs, ENV))
                dependency = job if job in needs else "core"
                for result in ("failure", "cancelled", "timed_out"):
                    self.assertFalse(check([lane], needs | {dependency: dict(result=result)}, ENV))

    def test_version_only_needs_static_identity_and_no_consumers(self):
        needs = combined(["identity"])
        needs["sdk"] = {"result": "skipped"}
        self.assertTrue(check(["identity"], needs, ENV))
        for job in ("sdk", "release", "target_linux", "win_sdk", "android", "protocol_package"):
            self.assertFalse(check(["identity"], needs | {job: {"result": "success"}}, ENV))

    def test_windows_native_gate_requires_independent_adapter_and_consumers(self):
        needs = combined(["windows"])
        needs["classify"]["outputs"]["targets"] = '["windows-link"]'
        needs["win_sdk"]["result"] = "skipped"
        needs["windows_native"] = {"result": "success"}
        self.assertTrue(check(["windows"], needs, ENV))
        for job in ("windows_adapter", "windows_native"):
            for result in ("skipped", "failure", "cancelled"):
                self.assertFalse(check(["windows"], {**needs, job: {"result": result}}, ENV))

    def test_selected_jobs_must_all_succeed(self):
        for lane in JOBS:
            good = combined([lane])
            self.assertTrue(check([lane], good, ENV), lane)
            for job in JOBS[lane]:
                self.assertFalse(check([lane], {k: v for k, v in good.items() if k != job}, ENV))
                for result in ("failure", "cancelled", "skipped", "", None):
                    bad = {key: dict(value) for key, value in good.items()}
                    bad[job]["result"] = result
                    self.assertFalse(check([lane], bad, ENV), (lane, job, result))
            good["classify"]["result"] = "failure"
            self.assertFalse(check([lane], good, ENV))
        self.assertFalse(check([], {"classify": {"result": "success"}}))
        self.assertFalse(check(["unknown"], {"classify": {"result": "success"}}))
        self.assertFalse(check(["web", "web"], {"classify": {"result": "success"}}))

    def test_consumer_receipts_must_match_scope_run_and_attempt(self):
        for lanes, job in [(["web_server"], "web_server"), (["windows", "rnw"], "rnw"), (["rnw"], "rnw")]:
            needs = combined(lanes)
            self.assertTrue(check(lanes, needs, ENV))
            for invalid in ("", NATIVE + ":other", "41:" + WEB[3:], WEB.replace(":1:", ":3:")):
                needs[job]["outputs"]["verified"] = invalid
                self.assertFalse(check(lanes, needs, ENV))

    def test_release_adapter_calls_current_verifier_with_checkout_tree(self):
        import ast
        import inspect
        import textwrap

        workflow = (ROOT / ".github/workflows/rn-execute.yml").read_text()
        step = workflow.split("bash .github/routing/apple-adapter.sh", 1)[1]
        code = step.split("python - <<'PYTHON'", 1)[1].split("\n          PYTHON", 1)[0]
        statements = ast.parse(textwrap.dedent(code)).body
        tree, call = statements[-2:]
        self.assertEqual(ast.unparse(tree.targets[0]), "tree")
        self.assertEqual(ast.literal_eval(tree.value.func.value.args[0]), ["git", "rev-parse", "HEAD^{tree}"])
        self.assertEqual(ast.unparse(call.value.func), "verify_files")
        bound = inspect.signature(verify_files).bind(*call.value.args)
        self.assertEqual(ast.unparse(bound.arguments["tree"]), "tree")
        self.assertEqual(ast.literal_eval(bound.arguments["selected"]), {"adapter"})

    def test_digests_and_source_of_apple_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            adapter = out / "adapter"
            for target in ("ios", "ipados"):
                (adapter / target).mkdir(parents=True)
                (adapter / target / "summary.json").write_text(json.dumps(dict(
                    sourceCommit=ENV["GITHUB_SHA"], physicalExecution=False,
                    executionKind="logical-reference", applicableCount=28)))
            manifest = dict(format="axiom-platform-apple-evidence-manifest-v1", sourceCommit=ENV["GITHUB_SHA"],
                            targets=["ios", "ipados"], files=[dict(path=k, sha256=v) for k, v in files(adapter).items()])
            (adapter / "manifest.json").write_text(json.dumps(manifest))
            install = out / "ci-native-install-ios-arm64"
            install.mkdir()
            library = install / "axiom"
            library.write_bytes(b"sample")
            evidence = dict(format="axiom-ci-native-verification-v1", target="ios-arm64",
                            source_revision=ENV["GITHUB_SHA"], run_id="42", run_attempt="2",
                            qualification="NOT_QUALIFIED", files=files(install), tree=TREE,
                            apple=dict(platform="IOS", arch="arm64", configuration="Release", sdk_build="build",
                                       pch=apple_build.MODULES, pch_users=17, cache="job-local", toolchain="d" * 64))
            (out / "ci-native-evidence-ios-arm64.json").write_text(json.dumps(evidence))
            verify_files(out, adapter, {"adapter", "device"}, ENV, TREE)
            with self.assertRaises(ValueError):
                verify_files(out, adapter, {"device"}, ENV, "0" * 40)
            for change in ({"platform": "IOSSIMULATOR"}, {"arch": "x86_64"}, {"pch_users": 0},
                           {"pch": []}, {"cache": "remote"}):
                wrong = evidence | {"apple": evidence["apple"] | change}
                (out / "ci-native-evidence-ios-arm64.json").write_text(json.dumps(wrong))
                with self.assertRaises(ValueError):
                    verify_files(out, adapter, {"device"}, ENV, TREE)
            (out / "ci-native-evidence-ios-arm64.json").write_text(json.dumps(evidence))
            for role in ("adapter", "device"):
                with self.assertRaises(ValueError):
                    verify_files(out, adapter, {role}, ENV | {"GITHUB_SHA": "b" * 40}, TREE)
            library.write_bytes(b"changed")
            (adapter / "ios/summary.json").unlink()
            for role in ("adapter", "device"):
                with self.assertRaises(ValueError):
                    verify_files(out, adapter, {role}, ENV, TREE)

    def test_missing_or_incomplete_local_mac_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            for key in UPLOADS | {"tests"}:
                with self.assertRaises(FileNotFoundError):
                    verify_files(out, out, {key}, ENV, TREE)
            ok = "# pass 21\n# fail 0\n# skipped 0\n# cancelled 0\n# todo 0\n"
            tap = out / "headless.tap"
            tap.write_text(ok)
            verify_files(out, out, {"tests"}, ENV, TREE)
            for wrong in (ok.replace("21", "20"), ok.replace("skipped 0", "skipped 1"),
                          ok.replace("fail 0", "fail 1"), ok.replace("cancelled 0", "cancelled 1"), ok + ok):
                tap.write_text(wrong)
                with self.assertRaises(ValueError):
                    verify_files(out, out, {"tests"}, ENV, TREE)

    def test_mixed_release_gate_rejects_dag_mismatch(self):
        needs = {job: {"result": "success"} for job in ("classify", "ci", "release")}
        needs["sdk"] = {"result": "skipped"}
        self.assertTrue(check(["ci", "release"], needs))
        needs["sdk"]["result"] = "failure"
        self.assertFalse(check(["ci", "release"], needs))
        needs["sdk"]["result"] = "success"
        needs["release"]["result"] = "skipped"
        self.assertFalse(check(["ci", "release", "web"], needs))

    def test_pre_checkout_windows_identity_and_pr_trust(self):
        hosted = (ROOT / ".github/workflows/sdk-execute.yml").read_text()
        guard = hosted.split("    steps: &producer-steps\n", 1)[1].split("\n      - ", 1)[0]
        self.assertIn("github-hosted/Windows/X64", guard)
        self.assertIn("$env:GITHUB_JOB -cne 'validate-windows'", guard)
        self.assertIn("$env:PARENT_RUN -cne $env:GITHUB_RUN_ID", guard)
        local = (ROOT / ".github/workflows/main-local-win.yml").read_text()
        step = local.split("      - name: Verify Windows desktop machine before checkout\n")[1]
        self.assertIn("-cne 'windows-ci-02/Windows/X64') { throw 'Wrong runner' }", step.split("\n      - ", 1)[0])
        pr = (ROOT / ".github/workflows/pr-gate.yml").read_text()
        self.assertNotIn("pull_request_target:", pr)
        self.assertNotIn("self-hosted", pr)
        self.assertNotIn(": write", pr)
        self.assertNotIn("persist-credentials: true", pr)

    def test_workflow_calls_gate_with_all_required_results(self):
        workflow = (ROOT / '.github/workflows/pr-gate.yml').read_text()
        gate = workflow.split('  pr-gate:\n', 1)[1]
        self.assertIn('if: ${{ always() }}', gate)
        self.assertIn('if: ${{ cancelled() }}', gate)
        self.assertIn('run: exit 1', gate)
        self.assertIn('if: ${{ !cancelled() }}', gate)
        self.assertIn('NEEDS: ${{ toJSON(needs) }}', gate)
        self.assertIn('python3 -m tools.ci.pr_gate', gate)
        for job in set().union(*map(set, JOBS.values())) | {'classify'}:
            self.assertIn(f'  {job}:\n', workflow)
            self.assertIn(job, gate.split('needs: [', 1)[1].split(']', 1)[0].split(', '))
        self.assertEqual(workflow.count('name: pr-gate'), 1)

    def test_sdk_uploads_evidence_not_the_build_tree(self):
        workflow = (ROOT / '.github/workflows/ci-sdk.yml').read_text()
        self.assertIn('out/ci-build-${{ matrix.platform }}/evidence', workflow)
        self.assertIn('out/ci-build-${{ matrix.platform }}/sdk-consumer-regressions.xml', workflow)
        self.assertNotIn('path: out/ci-build-${{ matrix.platform }}\n', workflow)
        self.assertIn('retention-days: 1', workflow)

    def test_plugin_uses_verified_official_orca_test_host(self):
        workflow = (ROOT / '.github/workflows/pr-gate.yml').read_text()
        plugin = workflow.split('  plugin:\n', 1)[1].split('  mcp:\n', 1)[0]
        self.assertIn('orca-ide_1.4.319_amd64.deb', plugin)
        self.assertIn('0b55cd3bb0f9f0844647f453c71f4dbbb05c80fb808c5e8b47986685e4ea5a51', plugin)
        self.assertIn('sha256sum --check', plugin)
        self.assertIn('plugin test plugins/axiom-orca', plugin)
        self.assertIn('validate_special.py plugin', plugin)

    def test_mcp_depends_on_same_run_verified_web_sdk(self):
        workflow = (ROOT / '.github/workflows/pr-gate.yml').read_text()
        mcp = workflow.split('  mcp:\n', 1)[1].split('  protocol_package:\n', 1)[0]
        self.assertIn('needs: [classify, sdk]', mcp)
        self.assertIn('artifact-ids: ${{ needs.sdk.outputs.web_id }}', mcp)
        self.assertIn('tools.ci.test_mcp_sdk', mcp)
        self.assertEqual(JOBS['mcp'], ('sdk', 'mcp'))
        sdk = (ROOT / '.github/workflows/ci-sdk.yml').read_text()
        self.assertIn('out/ci-assets/axiom-sdk-js.zip', sdk)
        self.assertIn("matrix.platform == \'web\' && inputs.mcp_artifact", sdk)

    def test_default_paths_keep_ios_without_macos_desktop(self):
        pr = (ROOT / '.github/workflows/pr-gate.yml').read_text()
        for forbidden in ("  apple:\n", "  apple_adapter:\n", "  mac_bundle:\n", "  headless:\n", "macos-15"):
            self.assertNotIn(forbidden, pr)
        self.assertIn("logical_apple_on_linux: true", pr)
        main = (ROOT / '.github/workflows/main-regression.yml').read_text()
        bundle = main.split('  apple:\n', 1)[1].split('  native:\n', 1)[0]
        self.assertIn('if: *mac-hosted', bundle)
        self.assertIn('uses: ./.github/workflows/pr-ios.yml', bundle)
        self.assertIn('regression_sha: ${{ github.sha }}', bundle)
        self.assertIn("simulator: ${{ 'true' }}", bundle)
        self.assertNotIn('platform: apple', main)
        self.assertNotIn('ios-arm64', main)
        self.assertNotIn('ios-simulator-arm64', main)
        self.assertNotIn('macos-arm64', main)
        self.assertIn('logical_apple_on_linux: true', main)
        semantic = (ROOT / '.github/workflows/semantic-sdk-consumer-validation.yml').read_text()
        self.assertIn('inputs.include_macos &&', semantic)
        self.assertIn('inputs.include_ios &&', semantic)
        cross = semantic.split('  cross:\n', 1)[1].split('    runs-on:', 1)[0]
        self.assertIn('"ios-arm64"', cross)
        self.assertIn('"ios-simulator-arm64"', cross)
        for field in ('include_macos', 'include_ios'):
            call_inputs = semantic.split('  workflow_call:', 1)[1].split('  workflow_dispatch:', 1)[0]
            self.assertIn(f'{field}:\n        required: false\n        type: boolean\n        default: true', call_inputs)
        native = (ROOT / '.github/workflows/ci-native.yml').read_text()
        self.assertIn('workflow_dispatch:', native)
        self.assertIn('macos-arm64', native)

    def test_semantic_and_skia_consumer_matrices_preserve_optional_targets(self):
        semantic = (ROOT / '.github/workflows/semantic-sdk-consumer-validation.yml').read_text()
        skia = (ROOT / '.github/workflows/r1-full-consumer-validation.yml').read_text()
        def options(text, field):
            match = re.search(r"inputs\." + field + r" && '([^']+)' \|\| '([^']+)'", text)
            self.assertIsNotNone(match, field)
            return tuple(json.loads(item) for item in match.groups())
        full, ordinary = options(semantic, 'include_macos')
        self.assertEqual({x['key'] for x in full} - {x['key'] for x in ordinary}, {'macos-arm64', 'macos-x64'})
        full, ordinary = options(semantic, 'include_ios')
        self.assertEqual({x['key'] for x in full} - {x['key'] for x in ordinary}, {'ios-arm64', 'ios-simulator-arm64'})
        full, ordinary = options(skia.split('  fetch-release:', 1)[1].split('  source-free-smoke:', 1)[0], 'include_macos')
        self.assertEqual(set(full) - set(ordinary), {'macos-arm64-metal', 'macos-x64-metal'})
        self.assertTrue({'ios-arm64-metal', 'ios-simulator-arm64-metal'} <= set(ordinary))
        full, ordinary = options(skia.split('  source-free-smoke:', 1)[1], 'include_macos')
        self.assertEqual({x['target'] for x in full} - {x['target'] for x in ordinary}, {'macos-arm64-metal', 'macos-x64-metal'})
        self.assertTrue({'ios-arm64-metal', 'ios-simulator-arm64-metal'} <= {x['target'] for x in ordinary})
        caller = (ROOT / '.github/workflows/r1-full-producer-contract.yml').read_text()
        self.assertIn("include_macos: ${{ needs.classify.outputs.desktop == 'true' }}", caller)
        self.assertIn('include_macos:\n        required: false\n        type: boolean\n        default: true', skia)

    def test_gate_process_fails_closed_on_bad_environment(self):
        env = {**os.environ, 'SELECTION': 'broken', 'NEEDS': '{}'}
        result = subprocess.run([sys.executable, '-m', 'tools.ci.pr_gate'], cwd=ROOT, env=env, capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        env.update({'SELECTION': '["docs"]', 'NEEDS': json.dumps({'classify': {'result': 'success'}, 'docs': {'result': 'success'}})})
        self.assertNotEqual(subprocess.run([sys.executable, '-m', 'tools.ci.pr_gate'], cwd=ROOT, env=env, capture_output=True).returncode, 0)
        env.update(GITHUB_SHA=targets.git("rev-parse", "HEAD").decode().strip(),
                   GITHUB_RUN_ID="123", GITHUB_RUN_ATTEMPT="1")
        plan = dict(targets.identity(env), selected=["docs"], tasks=[], policy=targets.digest(),
                    simulator=False, mac="none", apple_targets=[])
        needs = json.loads(env["NEEDS"])
        needs["classify"]["outputs"] = dict(plan=json.dumps(plan), selected='["docs"]',
                                            targets="[]", groups="[]", mac="none", simulator="false", apple_targets="[]")
        env["NEEDS"] = json.dumps(needs)
        self.assertEqual(subprocess.run([sys.executable, '-m', 'tools.ci.pr_gate'], cwd=ROOT, env=env, capture_output=True).returncode, 0)

    def test_full_decision_requires_passing_jobs_and_matching_revision(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'platform-release-decision-1.json').write_text(json.dumps({'decision': 'PASS', 'identity': {'sourceCommit': 'abc'}}))
            self.assertTrue(check_full('success', 'success', 1, 'abc', root))
            for job in ('failure', 'cancelled', 'skipped'):
                self.assertFalse(check_full('success', job, 1, 'abc', root))
            self.assertFalse(check_full('success', 'success', 1, 'other', root))
            self.assertFalse(check_full('success', 'success', 2, 'abc', root))

    def test_regression_proof_is_same_attempt_and_complete(self):
        root = ROOT / '.github/workflows'
        main = (root / 'main-regression.yml').read_text()
        for file in ['main-regression', 'main-local-win', 'main-local-mac']:
            triggers = (root / (file + '.yml')).read_text().split('permissions:')[0]
            self.assertNotRegex(triggers, r'(?m)^  (push|pull_request|schedule):')
            self.assertIn('workflow_call:' if file == 'main-regression' else 'workflow_dispatch:', triggers)
        callers = [f.name for f in root.glob('*.yml') if 'uses: ./.github/workflows/main-regression.yml' in f.read_text()]
        self.assertEqual(callers, ['sdk-execute.yml'])
        sdk = (root / 'sdk-execute.yml').read_text()
        self.assertEqual(sdk.count('uses: ./.github/workflows/main-regression.yml'), 1)
        regression = sdk.split("  full-regression:\n", 1)[1].split("\n  release-semantic:", 1)[0]
        self.assertIn("needs: identity", regression)
        self.assertIn("!cancelled()", regression)
        self.assertIn("needs.identity.result == 'success'", regression)
        self.assertIn("(github.event_name == 'push' || inputs.publish_release)", regression)
        self.assertIn("startsWith(github.ref, 'refs/tags/v')", regression)
        self.assertIn("uses: ./.github/workflows/main-regression.yml", regression)
        self.assertIn('mac-owner:\n    needs: identity', sdk)
        self.assertIn("'owner-preflight' || 'owner'", sdk)
        self.assertIn("needs.regression-proof.result == 'success'", sdk)
        self.assertNotIn('listWorkflowRuns', sdk)
        names = main.split('  gate:\n')[1].split('needs: [')[1].split(']')[0].split(', ')
        sha = 'a' * 40
        env = dict(GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_RUN_ID='42', GITHUB_RUN_ATTEMPT='1', GITHUB_SHA=sha,
                   GITHUB_REF='refs/tags/v1.2.3', CONTROL_SHA=sha)
        self.assertNotIn('route_win', main)
        self.assertIn('  windows:\n    if: ${{ !inputs.hosted }}\n    needs: admit\n    uses: ./.github/workflows/ci-sdk.yml', main)
        proof = f'42:1:{sha}:refs/tags/v1.2.3'
        jobs = {k: dict(result='success') for k in names}
        jobs['route_mac']['outputs'] = dict(target='hosted')
        jobs['apple']['outputs'] = dict(device='success', simulator='success', adapter='success', evidence=proof)
        local = jobs | dict(route_mac=dict(result='success', outputs=dict(target='local')),
                            apple=dict(result='skipped'), web=dict(result='skipped'))
        self.assertEqual(check_regression(local, env), proof)
        for key in ('route_mac','native','semantic','windows'):
            self.assertFalse(check_regression(local | {key:dict(result='failure')}, env))
        for event in ('push', 'workflow_dispatch'):
            env['GITHUB_EVENT_NAME'] = event
            self.assertEqual(check_regression(jobs, env), proof)
            self.assertFalse(check_regression(jobs | {'route_mac':dict(result='success', outputs=dict(target='local'))}, env))
            for k in names:
                self.assertFalse(check_regression({n:v for n,v in jobs.items() if n != k}, env))
                for result in ('failure','cancelled','abandoned','skipped'):
                    self.assertFalse(check_regression({**jobs, k:dict(jobs[k], result=result)}, env))
            for field in ('GITHUB_RUN_ATTEMPT','GITHUB_SHA','GITHUB_REF','CONTROL_SHA'):
                self.assertFalse(check_regression(jobs, dict(env, **{field:'2'})))

    def test_skia_selected_result_is_not_silently_skipped(self):
        self.assertTrue(check_skia('none', 'success', 'skipped', 'skipped'))
        self.assertTrue(check_skia('consumer', 'success', 'skipped', 'success'))
        self.assertTrue(check_skia('full', 'success', 'success', 'skipped'))
        self.assertFalse(check_skia('full', 'success', 'skipped', 'skipped'))
        self.assertFalse(check_skia('consumer', 'success', 'skipped', 'cancelled'))
        self.assertFalse(check_skia('', 'success', 'skipped', 'skipped'))
        self.assertFalse(check_skia('none', 'failure', 'skipped', 'skipped'))


if __name__ == '__main__':
    unittest.main()
