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
    def test_local_bundle_keeps_distinct_attempt_and_exact_targets(self):
        selection = ["macos", "mac_host"]
        needs = combined(selection)
        plan = needs["classify"]["outputs"]
        plan.update(local_bundle="true", targets='["apple-host"]', groups='["mac"]')
        outputs = needs["mac_bundle"]["outputs"]
        proof = dict(parent=42, child=88, proxy=100, job=101, runner=490, attempt=1,
                     base="base", head="head", tree=TREE, merge=ENV["GITHUB_SHA"],
                     inner="a"*64, outer="sha256:"+"b"*64, artifact=17,
                     roles=["apple-host","mac_host","macos-arm64"])
        with tempfile.TemporaryDirectory() as root:
            event = Path(root) / "event.json"
            event.write_text(json.dumps(dict(pull_request=dict(base=dict(sha="base"),head=dict(sha="head")))))
            env = ENV | dict(GITHUB_EVENT_PATH=str(event), GITHUB_RUN_ATTEMPT="1")
            outputs["evidence"] = json.dumps(proof)
            self.assertTrue(check(selection, needs, env))
            for bad in [dict(child=42),dict(roles=["macos-arm64"]),dict(tree="wrong"),dict(head="stale"),
                        dict(artifact=0),dict(runner=89),dict(attempt=2),dict(inner="")]:
                outputs["evidence"] = json.dumps(proof | bad)
                self.assertFalse(check(selection, needs, env))

    def test_reviewed_headless_requires_matching_web_and_all_suites(self):
        needs = combined(MAC)
        tasks = sorted(targets.mac_consumers.ALL)
        plan = needs["classify"]["outputs"]
        plan.update(local_bundle="true", targets=json.dumps(tasks), groups='["mac"]')
        outputs = needs["headless"]["outputs"]
        browser_in = "71:sha256:" + "e" * 64 + ":" + "f" * 64
        browser_out_sha = "9" * 64
        proof = dict(parent=42, child=88, proxy=100, job=101, runner=666, attempt=1,
                     base="base", head="head", tree=TREE, merge=ENV["GITHUB_SHA"],
                     inner="a"*64, outer="sha256:"+"b"*64, artifact=17, web=WEB, web_identity=ARCHIVE,
                     browser_in=browser_in, browser_out_sha256=browser_out_sha,
                     roles=sorted(json.loads(plan["apple_targets"]) + ["mac_host"] + tasks))
        browser_proof = ":".join(("42", "88", ENV["GITHUB_SHA"], TREE, "b" * 64, "f" * 64, browser_out_sha, "linux-chrome"))
        with tempfile.TemporaryDirectory() as root:
            event = Path(root) / "event.json"
            event.write_text(json.dumps(dict(pull_request=dict(base=dict(sha="base"),head=dict(sha="head")))))
            env = ENV | dict(GITHUB_EVENT_PATH=str(event), GITHUB_RUN_ATTEMPT="1")
            outputs["evidence"] = json.dumps(proof)
            outputs["browser_proof"] = browser_proof
            self.assertTrue(check(MAC, needs, env))
            for bad in [dict(web="wrong"), dict(web_identity="wrong"), dict(browser_in="wrong"),
                        dict(browser_out_sha256="wrong"), dict(roles=proof["roles"][:-1])]:
                outputs["evidence"] = json.dumps(proof | bad)
                self.assertFalse(check(MAC, needs, env))
            outputs["evidence"] = json.dumps(proof)
            for bad_bp in ("", browser_proof.replace("linux-chrome", "mac"), browser_proof.replace("88", "89")):
                outputs["browser_proof"] = bad_bp
                self.assertFalse(check(MAC, needs, env))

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
        for lane in LANES:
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

    def test_server_reuse_requires_the_real_installed_bundle_step(self):
        lanes = ["headless", "web_server"]
        needs = combined(lanes)
        self.assertTrue(check(lanes, needs, ENV))
        mac = needs["headless"]["outputs"]
        proof = json.loads(mac["evidence"])
        proof["steps"].remove("server")
        mac["evidence"] = json.dumps(proof)
        self.assertFalse(check(lanes, needs, ENV))

    def test_headless_alone_requires_the_verified_web_producer(self):
        needs = combined(["headless"])
        producer_result = needs.pop("sdk")
        self.assertFalse(check(["headless"], needs, ENV))
        for result in ("skipped", "failure", "cancelled", "success"):
            needs["sdk"] = dict(producer_result, result=result)
            self.assertEqual(check(["headless"], needs, ENV), result == "success")
        workflow = (ROOT / ".github/workflows/pr-gate.yml").read_text()
        producer = workflow.split("\n  sdk:\n", 1)[1].split("\n  win_sdk:", 1)[0]
        for line in ("if:", "mcp_artifact:"):
            self.assertIn("contains(fromJSON(needs.classify.outputs.selected), 'headless')",
                          producer.split(line, 1)[1].splitlines()[0])
        job = re.split(r"\n  [\w-]+:", workflow.split("\n  headless:\n", 1)[1])[0]
        self.assertIn("needs: classify", job)
        self.assertNotIn("needs.sdk", job)
        self.assertIn("actions: read", job)
        self.assertIn("needs.classify.outputs.mac == 'headless'", job)
        other = workflow.split("\n  mac_bundle:\n")[1].split("\n  protocol_package:")[0]
        self.assertIn("needs: classify", other)
        self.assertNotIn("needs.sdk", other)
        self.assertNotIn("uses: ./.github/workflows/pr-ios.yml", workflow)
        for caller in (job, other):
            self.assertIn("uses: ./.github/workflows/pr-mac.yml", caller)
            self.assertNotIn("secrets", caller)
        job = (ROOT / ".github/workflows/pr-mac.yml").read_text()
        self.assertEqual(job.count("runs-on: macos-15"), 1)
        self.assertEqual(job.count("runs-on: ubuntu-24.04"), 2)
        self.assertIn("  browser_reopen:\n", job)
        self.assertIn("MODE: reopen", job)
        self.assertIn("runs-on: macos-15", job)
        self.assertNotIn("secrets.", job)
        from tools.ci import mac_schedule
        self.assertEqual(job.count("run: python -m tools.ci.mac_schedule desktop"), 1)
        self.assertNotIn("verify_native_sdk.py", job)
        self.assertEqual(job.count("uses: ./.github/actions/pr-evidence"), 4)
        self.assertIn('test -n "$LINUX_WEB" && test "$LINUX_WEB" = "$WEB_RECEIPT"', job)
        for role in ("device", "simulator"):
            self.assertEqual(job.count("run: python -m tools.ci.mac_schedule diagnostic " + role), 1)
        self.assertEqual(job.count("DESKTOP_PAIR: ${{ steps.native.outputs.pair }}"), 2)
        self.assertEqual(job.count("run: python -m tools.ci.mac_schedule\n"), 1)
        self.assertEqual(mac_schedule.IOS, {"device": "ios-arm64", "simulator": "ios-simulator-arm64"})
        for role in (*mac_schedule.IOS, "headless"):
            self.assertEqual(job.count("run: python -m tools.ci.mac_schedule " + role), 1)
        self.assertEqual(job.count("if-no-files-found: error"), 4)
        self.assertEqual(job.count("tools.ci.headless_native"), 1)
        order = ["main-route.test.cjs", "mac_schedule desktop", "ci-native-evidence-macos-arm64.json",
                 "tools.ci.headless_native", "mac_schedule prebuild", "tools/ci/web_handoff.py", "test_mcp_sdk --headless",
                 "steps.download.outputs.portable", "test -n",
                 "npm run build", "id: schedule", "mac_schedule headless", "tools.ci.target_checks mac",
                 "git worktree add", "apple-adapter.sh", "Test: axiom_verification_build_boundary",
                 "boundary on: ", "boundary off: ", "tools.ci.pr_mac"]
        self.assertEqual([job.index(x) for x in order], sorted(job.index(x) for x in order))
        self.assertIn("WEB_RECEIPT: ${{ steps.download.outputs.web }}", job)
        for role in ("apple", "apple_adapter", "mac_host", "macos"):
            summary = re.split(r"\n  [\w-]+:", workflow.split(f"\n  {role}:\n", 1)[1])[0]
            self.assertIn("needs: [classify, mac_bundle, headless]", summary)
            self.assertRegex(summary, r"if: (?:>-\s+)?always\(\) && !cancelled\(\)")
            self.assertIn("bundled: ${{ needs.classify.outputs.reviewed != 'true' }}", summary)
            self.assertIn("needs.headless.outputs", summary)
            self.assertIn("needs.mac_bundle.outputs", summary)
        required = (ROOT / ".github/workflows/pr-apple-check.yml").read_text().rsplit("run: |", 1)[1]
        for reviewed in ("true", "false"):
            env = dict(ROLE="macos-arm64", BUNDLED="true", REVIEWED=reviewed, DECISION="skipped",
                       DARWIN="skipped", ADAPTER="skipped", NATIVE="skipped")
            for outcome in ("", "success", "failure", "cancelled", "skipped"):
                result = subprocess.run(["/bin/bash", "-ec", required], env=env | {"OUTCOME": outcome})
                self.assertEqual(result.returncode == 0, outcome == "success")

    def test_mac_subsets_and_reviewed_routes(self):
        for count in range(5):
            for subset in combinations(MAC, count):
                selection = list(subset) or ["docs"]
                for simulator in ("true", "false"):
                    needs = combined(selection, simulator)
                    self.assertTrue(check(selection, needs, ENV), selection)
                    self.assertEqual("sdk" in needs, "headless" in subset)
                    self.assertEqual("mac_bundle" in needs, bool(count and "headless" not in subset))
                    if count:
                        job = "headless" if "headless" in selection else "mac_bundle"
                        proof = json.loads(needs[job]["outputs"]["evidence"])
                        for role, expected in (("native", "headless" in subset or "macos" in subset),
                                               ("device", "apple" in subset),
                                               ("simulator", "apple" in subset and simulator == "true"),
                                               ("adapter", "apple" in subset)):
                            self.assertEqual(role in proof["uploads"], expected)
                        for result in ("skipped", "failure", "cancelled"):
                            self.assertFalse(check(selection, needs | {job: {"result": result}}, ENV))
                        needs["mac_bundle" if job == "headless" else "headless"] = needs[job]
                        self.assertFalse(check(selection, needs, ENV))
                self.assertEqual(check(selection, combined(selection, reviewed=True), ENV),
                                 count <= 1 and "headless" not in subset)

    def test_reject_incomplete_steps_and_wrong_sources(self):
        steps = outcomes(MAC)
        for key in steps:
            for result in ("failure", "cancelled", "skipped"):
                with self.assertRaises(ValueError):
                    collect(steps | {key: {"outcome": result}}, MAC, "true", WEB, ENV, ALL_ROLES, TREE)
        steps["consumer"]["outputs"]["proof"] = NATIVE[:-1] + "1"
        with self.assertRaises(ValueError):
            collect(steps, MAC, "true", WEB, ENV, ALL_ROLES, TREE)
        needs = combined(MAC)
        self.assertTrue(check(MAC, needs, ENV | {"GITHUB_RUN_ATTEMPT": "3"}))
        for key in ENV:
            self.assertFalse(check(MAC, needs, ENV | {key: "1"}))
        outputs = needs["headless"]["outputs"]
        proof = json.loads(outputs["evidence"])
        for key in outputs:
            bad = combined(MAC)
            del bad["headless"]["outputs"][key]
            self.assertFalse(check(MAC, bad, ENV))
        for field, wrong in (("source", NATIVE[:-1] + "3"), ("source", NATIVE.replace("42:", "43:")),
                             ("web", WEB[:-1] + "c"), ("steps", proof["steps"][:-1]),
                             ("uploads", {}), ("uploads", dict.fromkeys(UPLOADS, "1")),
                             ("uploads", proof["uploads"] | {"native": "0"})):
            outputs["evidence"] = json.dumps(proof | {field: wrong})
            self.assertFalse(check(MAC, needs, ENV))
        for wrong in (WEB.replace("42:", "41:"), WEB.replace("a", "f"), WEB.replace(":1:", ":3:")):
            needs["sdk"]["outputs"]["web_receipt"] = wrong
            outputs["evidence"] = json.dumps(proof | {"web": wrong})
            self.assertFalse(check(MAC, needs, ENV))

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
        apple = pr.split('  apple:\n', 1)[1].split('  apple_adapter:', 1)[0]
        self.assertIn('"ios-arm64"', apple)
        self.assertIn('"ios-simulator-arm64"', apple)
        self.assertNotIn('macos-arm64', apple)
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
            match = re.search(r"\(inputs\." + field + r" && '([^']+)' \|\| '([^']+)'\)", text)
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
        self.assertIn("full-regression:\n    needs: identity\n    if: (github.event_name == 'push' || inputs.publish_release) && startsWith(github.ref, 'refs/tags/v')", sdk)
        self.assertIn('mac-owner:\n    needs: [identity, regression-proof]', sdk)
        self.assertIn("needs.regression-proof.result == 'success'", sdk)
        self.assertNotIn('listWorkflowRuns', sdk)
        names = main.split('  gate:\n')[1].split('needs: [')[1].split(']')[0].split(', ')
        sha = 'a' * 40
        env = dict(GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_RUN_ID='42', GITHUB_RUN_ATTEMPT='1', GITHUB_SHA=sha,
                   GITHUB_REF='refs/tags/v1.2.3', CONTROL_SHA=sha)
        self.assertNotIn('route_win', main)
        self.assertIn('  windows:\n    if: github.event_name != \'push\'\n    needs: admit\n    uses: ./.github/workflows/ci-sdk.yml', main)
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
