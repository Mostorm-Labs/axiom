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
    def test_linux_probe_is_trusted_pr_only_and_has_no_checkout_or_token(self):
        workflow = (WORKFLOWS / 'sdk-preview-release.yml').read_text(encoding='utf-8')
        probe = workflow.split('  linux-runner-probe:\n', 1)[1].split('  protocol-candidate:\n', 1)[0]
        for guard in ("github.repository == 'Mostorm-Labs/axiom'", 'github.event.repository.private',
                      "github.event_name == 'pull_request'", "github.base_ref == 'main'",
                      "github.actor == (vars.AXIOM_LOCAL_ACTOR || 'luckievan')",
                      'github.triggering_actor == github.actor',
                      'github.event.pull_request.head.repo.full_name == github.repository',
                      'github.event.pull_request.user.login == github.actor',
                      '[self-hosted, Linux, X64, linux-amd64-ci-01]', 'permissions: {}'):
            self.assertIn(guard, probe)
        self.assertNotIn('actions/checkout', probe)
        self.assertNotIn('secrets.', probe)
        self.assertNotIn('github.token', probe)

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

    def test_manual_host_workflows_reference_checked_in_sources(self):
        for name in ('poc02.yml', 'poc03.yml'):
            workflow = (WORKFLOWS / name).read_text(encoding='utf-8')
            inputs = re.findall(r'(?:working-directory: |cache-dependency-path: |python3 |--fixture=)'
                                r'((?:verification/)?pocs/[^\s]+)', workflow)
            self.assertTrue(inputs, name)
            for relative in inputs:
                self.assertTrue((ROOT / relative).exists(), f'{name} references {relative}')

    def test_historical_hosts_are_available_only_on_request(self):
        for name in ('poc02.yml', 'poc03.yml', 'rf01.yml',
                     'g3-web-reference-host.yml', 'g3-windows-reference-host.yml'):
            events = trigger_block(name).split('on:\n', 1)[1].split('\njobs:', 1)[0]
            self.assertIn('  workflow_dispatch:', events)
            for automatic in ('  pull_request:', '  push:', '  schedule:'):
                self.assertNotIn(automatic, events, name)

    def test_g1_semantic_lane_owns_semantic_inputs_without_poc03_dependency(self):
        trigger = trigger_block("g1-semantic-codec.yml")
        self.assertIn('"runtime/semantic/**"', trigger)
        self.assertIn('"schema/axiom/v1/**"', trigger)
        self.assertIn('"tools/setup_build_environment.py"', trigger)
        self.assertNotIn("poc03", trigger.lower())
        self.assertNotIn("needs:", trigger)
        workflow = (WORKFLOWS / "g1-semantic-codec.yml").read_text(encoding="utf-8")
        self.assertIn("tools/setup_build_environment.py --core --semantic", workflow)
        self.assertIn('-DCMAKE_PREFIX_PATH="$AXIOM_SEMANTIC_RUNTIME_ROOT"', workflow)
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
        self.assertNotIn('"runtime/semantic/**"', triggers)
        for path in ('"tools/semantic/**"', '"tools/sdk/**"',
                     '".github/workflows/semantic-sdk-producer.yml"',
                     '"verification/tests/test_semantic_sdk_workflows.py"'):
            self.assertIn(path, triggers)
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
        self.assertIn("semantic-sdk.lock.json", workflow)
        skia = workflow.split("  skia-historical-consumer:", 1)[1].split("\n  sdk-infrastructure:", 1)[0]
        self.assertIn("tools/skia/fetch.py", skia)
        self.assertIn("android-x86_64-gles3", skia)
        self.assertNotIn("semantic-sdk-consumer-validation", skia)

    def test_pr_dag_owns_protocol_verification_except_for_standalone_workflow_edits(self):
        standalone = trigger_block("g0-platform-protocol-seed.yml")
        pr_paths = standalone.split("  pull_request:", 1)[1].split("  push:", 1)[0]
        self.assertNotIn('"verification/**"', pr_paths)
        self.assertIn('"verification/**"', standalone.split("  push:", 1)[1])
        self.assertIn("workflow_dispatch:", standalone)
        dag = (WORKFLOWS / "g0-pr-ci-dag.yml").read_text(encoding="utf-8")
        for check in ('"verification/**"', 'tools/validate_workspace.py',
                      '--boundary in-process --boundary serialized-loopback',
                      'git diff --exit-code -- platform/protocol/v1', 'name: platform/pr-gate'):
            self.assertIn(check, dag)

    def test_semantic_sdk_matrix_has_one_pr_entrypoint_for_infrastructure(self):
        consumer = (WORKFLOWS / "semantic-sdk-consumer-validation.yml").read_text(encoding="utf-8")
        pr_paths = consumer.split("  pull_request:", 1)[1].split("  workflow_dispatch:", 1)[0]
        for path in ('"semantic-sdk.lock.json"', '"tools/sdk/**"', '"deps.lock.json"',
                     '"runtime/semantic/CMakeLists.txt"', '"tools/setup_build_environment.py"'):
            self.assertIn(path, pr_paths)
        self.assertNotIn('"runtime/semantic/**"', pr_paths)
        environment = (WORKFLOWS / "build-environment-contract.yml").read_text(encoding="utf-8")
        self.assertIn("semantic-v2-detect:\n    if: github.event_name != 'pull_request'", environment)
        self.assertIn("semantic-v2-validation:\n    needs: semantic-v2-detect\n"
                      "    if: github.event_name != 'pull_request'", environment)
        for workflow in (environment, trigger_block("semantic-sdk-producer-contract.yml")):
            self.assertNotIn('- "verification/tests/test_ci_trigger_boundaries.py"', workflow)

    def test_g1_v2_evidence_uses_store_manifests_and_retains_v1_transition_marker(self):
        workflow = (WORKFLOWS / "g1-semantic-codec.yml").read_text(encoding="utf-8")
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

    def test_g45_manual_workflow_preserves_consumer_only_qualification(self):
        workflow = (WORKFLOWS / "g4-5-programmable-brush.yml").read_text(
            encoding="utf-8"
        )
        trigger = trigger_block("g4-5-programmable-brush.yml")
        self.assertIn("workflow_dispatch:", trigger)
        self.assertIn("windows-2025", workflow)
        self.assertIn("ubuntu-24.04", workflow)
        self.assertIn("macos-15", workflow)
        self.assertIn("AXIOM_BUILD_BRUSH_LAB=ON", workflow)
        web_job = workflow.split("  web:", 1)[1].split("\n  android:", 1)[0]
        self.assertIn("BUILD_TESTING=OFF", web_job)
        self.assertIn("tools/setup_build_environment.py --core", workflow)
        self.assertIn('"ndk;27.2.12479018"', workflow)
        self.assertNotIn("bootstrap_deps.py --semantic-codec", workflow)
        self.assertNotIn("tools/skia/build.py", workflow)
        self.assertIn("actions/upload-artifact@v4", workflow)

    def test_task_qualification_is_explicit_and_not_a_product_release_dependency(self):
        for name in ('g4-5-programmable-brush.yml', 'g4-6-c-qualification.yml',
                     'g4-7-qualification.yml'):
            workflow = (WORKFLOWS / name).read_text(encoding="utf-8")
            events = workflow.split("on:\n", 1)[1].split("\npermissions:", 1)[0].split("\nconcurrency:", 1)[0]
            self.assertIn("  workflow_dispatch:", events)
            for automatic in ("  pull_request:", "  push:", "  schedule:", "  workflow_run:"):
                self.assertNotIn(automatic, events, name)
            self.assertIn("actions/upload-artifact@v4", workflow)
        release = (WORKFLOWS / "sdk-preview-release.yml").read_text(encoding="utf-8")
        for name in ('g4-5-programmable-brush.yml', 'g4-6-c-qualification.yml', 'g4-7-qualification.yml'):
            self.assertNotIn(name, release)
        self.assertIn("  pull_request:", release)
        self.assertIn("  push:", release)
        self.assertIn("tools/release/build_preview.py", release)
        builder = (ROOT / "tools/release/build_preview.py").read_text(encoding="utf-8")
        for required in ('SDKWindowsPublicAdapter', 'FC02Text', 'FC00XRuntimeComposition',
                         'axiom_fc08_section_codec_tests.exe', 'verify_browser.mjs',
                         'sdk-consumer-regressions.xml'):
            self.assertIn(required, builder)

    def test_react_native_release_reuses_product_release_record(self):
        release = (WORKFLOWS / "sdk-preview-release.yml").read_text(encoding="utf-8")
        rn = (WORKFLOWS / "rn-sdk-release.yml").read_text(encoding="utf-8")
        github_job = release.split("\n  publish:\n", 1)[1].split("\n  publish-npm:\n", 1)[0]
        self.assertIn("needs: [identity, build, react-native, protocol-candidate]", github_job)
        self.assertIn("pattern: axiom-consumer-*", github_job)
        self.assertIn("name: axiom-consumer-native", rn)
        standalone = rn.split("- name: Package standalone native SDKs", 1)[1].split("- uses: actions/upload-artifact@v4", 2)
        for step in standalone[:2]:
            self.assertIn("if: inputs.release_build_number != ''", step)
        self.assertNotIn("if: inputs.release_build_number", standalone[2])
        self.assertNotIn("gh release create", rn)
        self.assertNotIn("npm publish", rn)
        npm_job = release.split("\n  publish-rn-npm:\n", 1)[1]
        self.assertIn("needs: publish", npm_job)
        self.assertIn("name: rn-sdk-packages", npm_job)
        self.assertIn("npm publish", npm_job)

    def test_react_native_android_and_web_probe_use_hosted_runner_contracts(self):
        rn = (WORKFLOWS / "rn-sdk-release.yml").read_text(encoding="utf-8")
        self.assertIn('"$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager"', rn)
        self.assertNotIn("sdkmanager --licenses", rn)
        probe = (ROOT / "tools/release/chrome_probe.mjs").read_text(encoding="utf-8")
        self.assertIn("AbortSignal.timeout(60000)", probe)
        self.assertIn("diagnostics()", probe)
        browser = (ROOT / "verification/sdk_js/verify_browser.mjs").read_text(encoding="utf-8")
        self.assertIn("method==='Page.navigate'?120000:90000", browser)


if __name__ == "__main__":
    unittest.main()
