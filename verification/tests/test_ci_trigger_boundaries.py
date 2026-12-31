import hashlib
import json
from pathlib import Path
import re
import runpy
import unittest


ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"


def trigger_block(name: str) -> str:
    return (WORKFLOWS / name).read_text(encoding="utf-8").split(
        "concurrency:", maxsplit=1
    )[0]


class CiTriggerBoundaryTest(unittest.TestCase):
    def test_linux_probe_is_removed_and_identity_keeps_public_pr_hosted(self):
        workflow = (WORKFLOWS / 'sdk-execute.yml').read_text(encoding='utf-8')
        self.assertNotIn('linux-runner-probe:', workflow)
        identity = workflow.split('  identity:\n', 1)[1].split('  browser-probe:\n', 1)[0]
        self.assertIn('ubuntu-24.04', identity)
        self.assertIn("github.event_name == 'pull_request'", identity)
        self.assertIn('github.event.repository.private', identity)

    def test_g0_bootstrap_keeps_original_source_identity(self):
        presets = json.loads((ROOT / 'CMakePresets.json').read_text(encoding='utf-8'))
        host = next(p for p in presets['configurePresets'] if p['name'] == 'host-debug')
        self.assertEqual(host['cacheVariables']['CANVAS_BUILD_POC01'], 'ON')
        # G0 hashes logical source names as well as content. A relocation alone
        # must not make a previously identical bootstrap corpus look different.
        expected = hashlib.sha256()
        for suffix in ('src/document.cpp', 'src/operations.cpp', 'src/scene_compiler.cpp',
                       'tests/conformance_test.cpp', 'tests/document_test.cpp',
                       'tests/operations_test.cpp', 'tests/scene_compiler_test.cpp'):
            logical = 'pocs/shared_engine/' + suffix
            expected.update(logical.encode() + b'\0')
            expected.update((ROOT / 'verification' / logical).read_bytes() + b'\0')
        bootstrap = runpy.run_path(str(ROOT / 'verification/tools/generate_semantic_bootstrap.py'))
        self.assertEqual(bootstrap['source_digest'](ROOT), expected.hexdigest())

    def test_retired_workflows_have_no_live_callers(self):
        for name in ('poc02', 'poc03', 'rf01', 'g3-web-reference-host', 'g3-windows-reference-host',
                     'g4-5-programmable-brush', 'g4-6-c-qualification', 'g4-7-qualification'):
            self.assertFalse((WORKFLOWS / (name + '.yml')).exists())
            for workflow in WORKFLOWS.glob('*.yml'):
                self.assertNotIn(name + '.yml', workflow.read_text(), workflow.name)

    def test_g1_semantic_lane_owns_semantic_inputs_without_poc03_dependency(self):
        trigger = trigger_block("g1-semantic-codec.yml")
        self.assertIn('workflow_call:', trigger)
        from tools.ci.classify import classify
        for path in ('runtime/semantic/source.cpp', 'schema/axiom/v1/a.proto', 'tools/setup_build_environment.py'):
            self.assertIn('core', classify([path]))
        self.assertNotIn("poc03", trigger.lower())
        self.assertNotIn("needs:", trigger)
        workflow = (WORKFLOWS / "g1-semantic-codec.yml").read_text(encoding="utf-8")
        self.assertIn("bash .github/routing/semantic-check.sh", workflow)
        workflow += (ROOT / ".github/routing/semantic-check.sh").read_text()
        self.assertIn("tools/setup_build_environment.py --core --semantic", workflow)
        import tempfile
        from unittest.mock import patch
        from tools.ci import linux_semantic
        self.assertIn("from tools.ci.linux_semantic import configure", workflow)
        with tempfile.TemporaryDirectory() as tmp, patch.dict(linux_semantic.os.environ, {
            "TARGET_KEY": "linux-x86_64", "AXIOM_SEMANTIC_RUNTIME_ROOT": tmp,
            "AXIOM_PROTOC": tmp,
        }), patch.object(linux_semantic.sys, "platform", "linux"), patch.object(
            linux_semantic.subprocess, "run"
        ) as run:
            linux_semantic.configure()
            run.assert_called_once()
            command = run.call_args.args[0]
            self.assertIn("-DCMAKE_PREFIX_PATH=" + Path(tmp).resolve().as_posix(), command)
            self.assertIn("-DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY", command)
            self.assertIn("-DCMAKE_BUILD_TYPE=Debug", command)
            self.assertTrue(run.call_args.kwargs["check"])
            linux_semantic.os.environ["TARGET_KEY"] = "macos-arm64"
            with self.assertRaises(RuntimeError):
                linux_semantic.configure()
            run.assert_called_once()
        self.assertNotIn("bootstrap_deps.py --semantic-codec", workflow)
        self.assertNotIn("-DProtobuf_DIR=", workflow)
        self.assertNotIn("-Dabsl_DIR=", workflow)
        self.assertNotIn("-Dutf8_range_DIR=", workflow)

    def test_build_environment_contract_is_consumer_only(self):
        workflow = (WORKFLOWS / "build-environment-contract.yml").read_text(
            encoding="utf-8"
        )
        self.assertIn("tools/setup_build_environment.py --core --semantic", workflow)
        self.assertIn("tools/skia/fetch.py", workflow)
        self.assertIn("r1-full-skia-sdk.lock.json", workflow)
        self.assertIn("android-x86_64-gles3", workflow)
        self.assertNotIn("bootstrap_deps.py --semantic-codec", workflow)
        self.assertNotIn("tools/skia/build.py", workflow)
        self.assertNotIn("git-sync-deps", workflow)
        self.assertNotIn("gh release create", workflow)

    def test_semantic_producer_keeps_business_changes_out_and_checks_new_orchestration(self):
        workflow = (WORKFLOWS / "semantic-sdk-producer-contract.yml").read_text()
        triggers = workflow.split("permissions:", 1)[0]
        self.assertIn('workflow_call:', triggers)
        from tools.ci.classify import classify
        self.assertNotIn('semantic_producer', classify(['runtime/semantic/source.cpp']))
        for path in ('tools/semantic/source.py', 'tools/sdk/source.py', '.github/workflows/semantic-sdk-producer.yml'):
            self.assertIn('semantic_producer', classify([path]))
        self.assertIn("needs.classify.outputs.should_build == 'true'", workflow)
        self.assertIn("uses: ./.github/workflows/semantic-sdk-producer.yml", workflow)

    def test_semantic_v2_consumer_validation_has_transition_gate_and_exact_matrix(self):
        workflow = (WORKFLOWS / "semantic-sdk-consumer-validation.yml").read_text(encoding="utf-8")
        self.assertIn("workflow_call:", workflow)
        self.assertIn("checkout_ref:", workflow)
        self.assertIn("ref: ${{ inputs.checkout_ref ||", workflow)
        self.assertIn("SEMANTIC_V2_NOT_LOCKED", workflow)
        self.assertIn("semantic-sdk.lock.json", workflow)
        for key in (
            "linux-x86_64", "windows-x64-msvc-static", "macos-arm64", "macos-x64",
            "ios-arm64", "ios-simulator-arm64", "android-arm64-v8a",
            "android-x86_64", "web-wasm32",
        ):
            self.assertIn(key, workflow)
        self.assertIn("tools/setup_build_environment.py --semantic", workflow)
        self.assertNotIn("AXIOM_SDK_STORE: ${{ runner.temp }}", workflow)
        self.assertIn('AXIOM_SEMANTIC_RUNTIME_ROOT', workflow)
        self.assertIn('AXIOM_PROTOC', workflow)
        self.assertNotIn("bootstrap_deps.py --semantic-codec", workflow)
        for forbidden in ("sdk_bytes", "sdk_url", "sdk_identity", "release_url"):
            self.assertNotIn(forbidden, workflow.lower())

    def test_build_environment_delegates_v2_matrix_without_rewriting_skia_consumer(self):
        workflow = (WORKFLOWS / "build-environment-contract.yml").read_text(encoding="utf-8")
        self.assertIn("uses: ./.github/workflows/semantic-sdk-consumer-validation.yml", workflow)
        self.assertIn("semantic-sdk.lock.json", (WORKFLOWS / "semantic-sdk-consumer-validation.yml").read_text())
        skia = workflow.split("  skia-historical-consumer:", 1)[1].split("\n  sdk-infrastructure:", 1)[0]
        self.assertIn("tools/skia/fetch.py", skia)
        self.assertIn("android-x86_64-gles3", skia)
        self.assertNotIn("semantic-sdk-consumer-validation", skia)

    def test_pr_dag_owns_protocol_verification_except_for_standalone_workflow_edits(self):
        standalone = trigger_block("g0-conformance.yml")
        self.assertNotIn('  pull_request:', standalone)
        self.assertNotIn('  push:', standalone)
        self.assertIn("workflow_dispatch:", standalone)
        dag = (WORKFLOWS / "g0-conformance.yml").read_text(encoding="utf-8")
        for check in ('workflow_call:', 'tools/validate_workspace.py',
                      '--boundary in-process --boundary serialized-loopback',
                      'git diff --exit-code -- platform/protocol/v1', 'name: platform/pr-decision'):
            self.assertIn(check, dag)

    def test_semantic_sdk_matrix_has_one_pr_entrypoint_for_infrastructure(self):
        consumer = (WORKFLOWS / "semantic-sdk-consumer-validation.yml").read_text(encoding="utf-8")
        self.assertNotIn('  pull_request:', consumer)
        from tools.ci.classify import classify
        for path in ('semantic-sdk.lock.json', 'tools/sdk/a.py', 'deps.lock.json', 'tools/setup_build_environment.py'):
            self.assertIn('infrastructure', classify([path]))
        environment = (WORKFLOWS / "build-environment-contract.yml").read_text(encoding="utf-8")
        self.assertNotIn("semantic-v2-detect:", environment)
        self.assertNotIn("semantic-v2-result:", environment)
        self.assertIn("uses: ./.github/workflows/semantic-sdk-consumer-validation.yml", environment)
        self.assertIn("needs: [preflight, native, cross]", consumer)
        import subprocess
        import textwrap
        script = textwrap.dedent(consumer.split("  result:\n")[1].split("run: |\n")[1])
        def passes(locked="true", native="success", cross="success", preflight="success"):
            return subprocess.run(["bash", "-ec", script], env=dict(
                LOCKED=locked, NATIVE=native, CROSS=cross, PREFLIGHT=preflight)).returncode == 0
        self.assertTrue(passes())
        self.assertTrue(passes("false", "skipped", "skipped"))
        self.assertFalse(passes("", "skipped", "skipped"))
        for result in ("failure", "cancelled", "skipped", ""):
            for job in ("native", "cross", "preflight"):
                self.assertFalse(passes(**{job: result}))
        for workflow in (environment, trigger_block("semantic-sdk-producer-contract.yml")):
            self.assertNotIn('- "verification/tests/test_ci_trigger_boundaries.py"', workflow)

    def test_g1_v2_evidence_uses_store_manifests_and_retains_v1_transition_marker(self):
        workflow = (WORKFLOWS / "g1-semantic-codec.yml").read_text(encoding="utf-8")
        workflow += (ROOT / ".github/routing/semantic-check.sh").read_text()
        self.assertIn("semantic-host-manifest.json", workflow)
        self.assertIn("semantic-runtime-manifest.json", workflow)
        self.assertIn("semantic-sdk.lock.json", workflow)
        self.assertIn(".deps/protobuf/.canvas-semantic-toolchain.json", workflow)
        self.assertIn("AXIOM_SEMANTIC_HOST_ROOT", workflow)
        self.assertIn("AXIOM_SEMANTIC_RUNTIME_ROOT", workflow)

    def test_g103_evidence_does_not_promote_poc03_to_gate_authority(self):
        generator = (ROOT / "verification/tools/generate_g1_03_evidence.py").read_text(
            encoding="utf-8"
        )
        self.assertIn("CI_TRIGGER_IS_NOT_GATE_AUTHORITY", generator)
        self.assertIn('"poc03RequiredForGate": False', generator)
        self.assertNotIn("poc03.yml", generator.lower())

    def test_cheap_boundary_contract_runs_only_static_python_validation(self):
        workflow = (WORKFLOWS / "ci-boundary-contract.yml").read_text(encoding="utf-8")
        self.assertIn("verification.tests.test_ci_trigger_boundaries", workflow)
        self.assertIn("ubuntu-24.04", workflow)
        self.assertNotIn("skia", workflow.lower())
        self.assertNotIn("android", workflow.lower())
        self.assertNotIn("windows", workflow.lower())

    def test_product_release_preserves_consumer_checks(self):
        release = (WORKFLOWS / "sdk-execute.yml").read_text(encoding="utf-8")
        self.assertNotIn("  pull_request:", release)
        self.assertIn("  push:", (WORKFLOWS / "sdk-preview-release.yml").read_text())
        self.assertIn("  workflow_call:", release)
        self.assertIn("tools/release/build_preview.py", release)
        builder = (ROOT / "tools/release/build_preview.py").read_text(encoding="utf-8")
        for required in ('SDKWindowsPublicAdapter', 'FC02Text', 'FC00XRuntimeComposition',
                         'axiom_fc08_section_codec_tests.exe', 'verify_browser.mjs',
                         'sdk-consumer-regressions.xml'):
            self.assertIn(required, builder)

    def test_native_release_reuses_product_release_record(self):
        release = (WORKFLOWS / "sdk-execute.yml").read_text(encoding="utf-8")
        rn = (WORKFLOWS / "rn-execute.yml").read_text(encoding="utf-8")
        github_job = release.split("\n  publish:\n", 1)[1].split("\n  publish-npm:\n", 1)[0]
        collector = release.split("  verify-release:\n", 1)[1].split("\n  cleanup-delivery:", 1)[0]
        self.assertIn("needs: [identity, mac-owner, build, build-windows, validate-windows, windows-relay, native-sdk, apple-relay, handoff]", collector)
        handoff = release.split("\n  handoff:\n", 1)[1].split("\n  verify-release:", 1)[0]
        for job in ("build", "build-windows", "native-sdk", "release-conformance", "release-semantic",
                    "protocol-candidate", "protocol-check"):
            self.assertIn(job, handoff.split("    needs: ")[1].splitlines()[0])
            self.assertIn(f"needs.{job}.result == 'success'", handoff)
        self.assertIn("local_delivery collect", collector)
        self.assertIn("needs: [mac-owner, identity, build, publish-web-first, verify-release, cleanup-delivery, regression-proof, release-conformance, release-semantic, protocol-candidate]", github_job)
        self.assertIn("--verify-release release-assets", github_job)
        self.assertIn("python3 -m tools.release.release_assets", github_job)
        assets = (ROOT / "tools/release/release_assets.py").read_text()
        self.assertIn("verify_draft(item, root", assets)
        create = assets.split("if action == 'create':")[1].split("return response['id']")[0]
        for required in ("git/ref/tags/", "git/tags/", "obj['object']['sha'] == body['target_commitish']"):
            self.assertLess(create.index(required), create.index("'--method', 'POST'"))
        self.assertIn("item = read(release_id)", assets)
        self.assertNotIn("--clobber", assets)
        for forbidden in ("gh release", "npm publish", "contents: write", "secrets.AXIOM_NPM_TOKEN", "AXIOM_STORE_TOKEN"):
            self.assertNotIn(forbidden, rn)
        # Native production has zero secrets; private store relay runs only on hosted Linux.
        self.assertEqual(rn.count('secrets.'), 0)
        for workflow in (release, rn):
            self.assertNotIn("actions/cache", workflow)
            self.assertEqual(workflow.count("actions: write"), 1)
            self.assertEqual(workflow.count("actions: write\n      contents: read\n    uses: ./.github/workflows/sdk-route.yml"), 1)
        self.assertNotIn("actions: write", rn.split("  native:\n", 1)[1])
        self.assertNotIn("actions: write", release.split("  protocol-candidate:\n", 1)[1])
        self.assertEqual(rn.count("actions/upload-artifact"), 6)
        self.assertEqual(rn.count("/native-manifest.json"), 4)
        self.assertEqual(rn.count("/sealed.age"), 1)
        self.assertNotIn("manual-apple.tar", rn)
        self.assertIn("/sealed.age", rn)
        self.assertNotIn("actions/download-artifact", rn)
        owners = [name for name, body in re.findall(r'^  ([a-z-]+):\n(.*?)(?=^  [a-z-]+:|\Z)', release, re.M | re.S)
                  for _ in range(body.count("actions/upload-artifact"))]
        self.assertEqual(owners, ["protocol-candidate", "build", "build", "build-windows", "verify-release", "verify-release"])
        self.assertEqual(release.count("actions/upload-artifact"), len(owners))
        windows, rest = release.split("\n  build-windows:\n")[1].split("\n  windows-relay:\n")
        relay = rest.split("\n  native-sdk:\n")[0]
        apple_relay = release.split("\n  apple-relay:\n")[1].split("\n  handoff:\n")[0]
        self.assertIn("permissions: &mac-read\n      contents: read\n      actions: read", release)
        for job in (windows, relay, apple_relay):
            self.assertIn("permissions: *mac-read", job)
            self.assertNotIn(": write", job)
        self.assertIn("runs-on: ubuntu-24.04", apple_relay)
        self.assertIn("environment: axiom-apple-relay", apple_relay)
        self.assertIn("python3 -I -B guard/tools/release/local_delivery.py relay-apple", apple_relay)
        self.assertNotIn("secrets.", windows)
        self.assertNotIn("environment:", windows)
        self.assertIn("github.event_name == 'workflow_dispatch' && inputs.publish_release", relay)
        self.assertIn("!(startsWith(github.ref, 'refs/tags/v')", relay)
        self.assertIn("&& github.ref_protected && needs.build-windows.outputs.windows_packet != ''", relay)
        self.assertIn("WINDOWS_PACKET: ${{ needs.build-windows.outputs.windows_packet }}", relay)
        self.assertIn("WINDOWS_RECEIPT: ${{ needs.build-windows.outputs.windows }}", relay)
        self.assertIn("needs.build-windows.outputs.windows_packet != '' && (github.event_name == 'push'", handoff)
        self.assertIn("|| needs.windows-relay.result == 'success'", handoff)
        self.assertIn("github.event.inputs.reviewed_sha == github.sha", handoff)
        self.assertIn("github.event_name == 'workflow_dispatch' && !inputs.publish_release && needs.validate-windows.result == 'success'", handoff)
        self.assertIn("WINDOWS_RECEIPT: ${{ needs.build-windows.outputs.windows || (github.event_name == 'workflow_dispatch' && !inputs.publish_release && needs.validate-windows.outputs.windows) || '' }}", collector)
        self.assertIn('"windows":"${{ needs.build-windows.outputs.windows_packet }}"', collector)
        self.assertNotIn("needs.windows-relay.outputs", collector)
        self.assertEqual(release.count("actions/download-artifact"), 0)
        self.assertIn("Verified protocol SHA256", release)
        for retired in ("publish-rn-npm", "winrn", "include_rn", "recover-241", "rn_publish"):
            self.assertNotIn(retired, release)
        self.assertNotIn("winrn", rn)

    def test_native_android_and_web_probe_use_local_toolchains(self):
        rn = (WORKFLOWS / "rn-execute.yml").read_text(encoding="utf-8")
        for text in (rn, (WORKFLOWS / "sdk-execute.yml").read_text()):
            self.assertIn("['mac-ci-arm64-02', 490], ['mac-ci-arm64-03-Gin', 666]", text)
            self.assertIn("job.runner_id !== ids.get(RUNNER_NAME)", text)
            self.assertIn("RUNNER_OS !== 'macOS' || RUNNER_ARCH !== 'ARM64'", text)
            self.assertIn("job.runner_id!==expected || !job.labels.includes(label)", text)
        self.assertNotIn("windows-ci-01/Windows/X64", rn)
        self.assertIn("native-mac.sh", rn)
        ndk = (ROOT / ".github/routing/ndk.sh").read_text()
        self.assertIn("27.2.12479018", ndk)
        self.assertIn("shasum -a 256 -c -", ndk)
        probe = (ROOT / "tools/release/chrome_probe.mjs").read_text(encoding="utf-8")
        self.assertIn("AbortSignal.timeout(60000)", probe)
        self.assertIn("diagnostics()", probe)
        browser = (ROOT / "verification/sdk_js/verify_browser.mjs").read_text(encoding="utf-8")
        self.assertIn("method==='Page.navigate'?120000:90000", browser)


if __name__ == "__main__":
    unittest.main()
