"""Replay protected regression and final-byte receipts without online authority."""
from contextlib import ExitStack
from copy import deepcopy
import json
import os
import sys
import zipfile
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch

from tools.ci import check_regression
from tools.release import candidate, local_delivery as delivery
from tools.release.tests.test_exchange import ENV, RUN, SHA, TAG

PROOF = f"{RUN}:1:{SHA}:{TAG}"


@patch.dict(os.environ, ENV, clear=True)
class Candidate(TestCase):
    def test_common_is_not_a_complete_proof(self):
        env = dict(ENV, STAGED="true", CONTROL_SHA=SHA)
        jobs = {job: dict(result="success") for job in check_regression.REQUIRED}
        for job in ("apple", "native", "web", "windows"):
            jobs[job]["result"] = "skipped"
        jobs["route_mac"]["outputs"] = dict(target="hosted")
        self.assertEqual(check_regression.check(jobs, env), "common:" + PROOF)
        for change in (dict(STAGED="false"), dict(GITHUB_EVENT_NAME="pull_request"),
                       dict(GITHUB_RUN_ATTEMPT="2"), dict(CONTROL_SHA="b"*40)):
            self.assertIsNone(check_regression.check(jobs, env | change))
        for name in jobs:
            for state in ("cancelled", "failure", "skipped", "success"):
                if state != jobs[name]["result"]:
                    self.assertIsNone(check_regression.check(jobs | {name: jobs[name] | {"result": state}}, env))

    def test_shadow_regression_uses_verified_source_after_main_advances(self):
        env = dict(ENV, STAGED='true', SHADOW='true', CONTROL_SHA='b'*40, GITHUB_RUN_NUMBER='71')
        jobs = {job: dict(result='success') for job in check_regression.REQUIRED}
        for job in ('apple', 'native', 'web', 'windows'):
            jobs[job]['result'] = 'skipped'
        jobs['route_mac']['outputs'] = dict(target='hosted')
        source = dict(run=int(RUN), attempt=1, sha=SHA, ref=TAG, build=71)
        env['SOURCE_PROOF'] = json.dumps(source)
        self.assertEqual(check_regression.check(jobs, env), 'common:' + PROOF)
        for change in ({'run': int(RUN)+1}, {'attempt': 2}, {'attempt': True}, {'sha':'c'*40},
                       {'ref':'refs/tags/v9.9.9'}, {'build': 72}):
            with self.subTest(change=change):
                self.assertIsNone(check_regression.check(jobs, env | {'SOURCE_PROOF': json.dumps(source | change)}))
        for invalid in ('', '{}', 'not json'):
            self.assertIsNone(check_regression.check(jobs, env | {'SOURCE_PROOF': invalid}))
        self.assertIsNone(check_regression.check(jobs, env | {'SHADOW': 'false'}))
        self.assertIsNone(check_regression.check(jobs | {'admit': {'result':'failure'}}, env))

    def test_later_common_regression_requires_same_attempt_source(self):
        env = dict(ENV, STAGED='true', SHADOW='true', CONTROL_SHA='b'*40,
                   GITHUB_RUN_NUMBER='71', GITHUB_RUN_ATTEMPT='2')
        jobs = {job: dict(result='success') for job in check_regression.REQUIRED}
        for job in ('apple', 'native', 'web', 'windows'):
            jobs[job]['result'] = 'skipped'
        jobs['route_mac']['outputs'] = {'target':'hosted'}
        source = dict(run=int(RUN), attempt=2, sha=SHA, ref=TAG, build=71)
        env['SOURCE_PROOF'] = json.dumps(source)
        self.assertEqual(check_regression.check(jobs, env), 'common:' + PROOF.replace(':1:', ':2:'))
        self.assertEqual(check_regression.check(jobs, env | {'GITHUB_EVENT_NAME':'workflow_dispatch'}),
                         'common:' + PROOF.replace(':1:', ':2:'))
        env['SOURCE_PROOF'] = json.dumps(source | {'attempt':1})
        self.assertIsNone(check_regression.check(jobs, env))

    def test_automatic_web_receipt_requires_live_assigned_producer(self):
        from tools.release import exchange
        env = dict(ENV, GITHUB_JOB='build', AXIOM_AUTO_PRODUCER='true', GITHUB_REF_PROTECTED='false')
        with patch.object(exchange, 'automatic_producer', return_value=True) as verify:
            self.assertTrue(candidate.automatic_web(env))
            verify.assert_called_once_with(env, 'web')
        with patch.object(exchange, 'automatic_producer', return_value=False):
            self.assertFalse(candidate.automatic_web(env))
        self.assertFalse(candidate.automatic_web(env | {'GITHUB_JOB':'publish'}))

    def test_automatic_handoff_still_requires_every_current_round_receipt(self):
        needs = self.fixtures()
        env = ENV | {'GITHUB_JOB':'handoff', 'AXIOM_AUTO_HANDOFF':'true', 'GITHUB_REF_PROTECTED':'false'}
        with patch.object(candidate, 'automatic_handoff', return_value=True), \
                patch('tools.release.native_evidence.verify'), patch('tools.release.github_read.GitHubRead'):
            self.assertEqual(candidate.validate_receipts(needs, env), PROOF)
            for name in needs:
                for status in ('failure', 'cancelled', 'skipped'):
                    with self.subTest(name=name, status=status), self.assertRaises(ValueError):
                        candidate.validate_receipts(needs | {name:{'result':status}}, env)
            bad = deepcopy(needs)
            bad['regression-proof']['outputs']['evidence'] = 'common:' + PROOF.replace(':1:', ':2:')
            with self.assertRaises(ValueError):
                candidate.validate_receipts(bad, env)

    def test_handoff_requires_live_assigned_trusted_job(self):
        from tools.release import trusted_run
        env = ENV | {'GITHUB_JOB':'handoff', 'AXIOM_AUTO_HANDOFF':'true'}
        event = {'fixture':True}
        proof = dict(run=int(RUN), attempt=1, sha=SHA, ref=TAG, build=int(ENV['GITHUB_RUN_NUMBER']))
        with patch.object(trusted_run, 'event_from_environment', return_value=event), \
                patch.object(trusted_run, 'admit', return_value=proof) as admit, \
                patch('tools.release.github_read.GitHubRead'):
            self.assertTrue(candidate.automatic_handoff(env))
            self.assertEqual(admit.call_args.args[:2], (event, 'handoff'))
            with patch.object(trusted_run, 'admit', side_effect=ValueError('foreign run')):
                self.assertFalse(candidate.automatic_handoff(env))
            with patch.object(trusted_run, 'admit', return_value=proof | {'attempt':2}):
                self.assertFalse(candidate.automatic_handoff(env))

    def test_later_handoff_attempt_rejects_prior_regression(self):
        needs = self.fixtures()
        proof = PROOF.replace(':1:', ':2:')
        needs['regression-proof']['outputs']['evidence'] = 'common:' + proof
        needs['native-sdk']['outputs']['validation'] = proof
        env = ENV | {'GITHUB_JOB':'handoff', 'AXIOM_AUTO_HANDOFF':'true',
                     'GITHUB_REF_PROTECTED':'false', 'GITHUB_RUN_ATTEMPT':'2'}
        with patch.object(candidate, 'automatic_handoff', return_value=True), \
                patch('tools.release.native_evidence.verify'), patch('tools.release.github_read.GitHubRead'):
            self.assertEqual(candidate.validate_receipts(needs, env), proof)
            needs['regression-proof']['outputs']['evidence'] = 'common:' + PROOF
            with self.assertRaises(ValueError):
                candidate.validate_receipts(needs, env)

    def test_local_apple_identity_only_grants_producer_staging(self):
        from tools.release import age_tool, apple_source
        for identity, scope, name in [('490','02','mac-ci-arm64-02'), ('666','03','mac-ci-arm64-03-Gin')]:
            env = dict(ENV, GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429',
                       GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_WORKFLOW_SHA=SHA, CONTROL_SHA=SHA,
                       GITHUB_JOB='native', RUNNER_OS='macOS', RUNNER_ARCH='ARM64',
                       RUNNER_ENVIRONMENT='self-hosted', RUNNER_NAME=name, AXIOM_RELEASE_MAC_ID=identity,
                       AXIOM_MAC_SCOPE=scope, DELIVER='true')
            manual = dict(env, GITHUB_EVENT_NAME='workflow_dispatch', AXIOM_MANUAL_REVIEW=SHA)
            self.assertTrue(apple_source.manual(manual))
            self.assertFalse(apple_source.release(manual))
            self.assertFalse(candidate.trusted(manual))
            for key in ('AXIOM_MANUAL_REVIEW','AXIOM_RECIPIENT','CONTROL_SHA','RUNNER_NAME','GITHUB_REF_PROTECTED','GITHUB_ACTOR'):
                self.assertFalse(apple_source.manual(dict(manual, **{key:'wrong'})))
            self.assertFalse(apple_source.manual(dict(manual, AXIOM_RECIPIENT='')))
            self.assertFalse(apple_source.manual(dict(manual, AXIOM_STORE_TOKEN='leaked')))
            with TemporaryDirectory() as temp, patch.dict(os.environ, manual, RUNNER_TEMP=temp):
                self.assertEqual(age_tool.cache_root(), Path(temp)/('sdk-'+RUN)/'age')
                self.assertEqual(delivery.stage_path(), Path(temp)/('axiom-delivery-'+RUN))
            with TemporaryDirectory() as temp, patch.dict(os.environ, manual | {'AXIOM_RECIPIENT': ''}, RUNNER_TEMP=temp):
                with self.assertRaises(ValueError):
                    age_tool.cache_root()
                with self.assertRaises(ValueError):
                    delivery.stage_path()
            self.assertTrue(apple_source.release(env))
            self.assertTrue(apple_source.release(dict(env, AXIOM_MAC_SCOPE='pool')))
            self.assertFalse(candidate.trusted(env))
            with TemporaryDirectory() as temp, patch.dict(os.environ, env, RUNNER_TEMP=temp):
                self.assertEqual(age_tool.cache_root(), Path(temp)/('sdk-'+RUN)/'age')
                self.assertEqual(delivery.stage_path(), Path(temp)/('axiom-delivery-'+RUN))
                for key in env.keys() - {'GH_TOKEN'}:
                    with self.subTest(key=key), patch.dict(os.environ, {key:'foreign'}):
                        self.assertFalse(apple_source.release(os.environ))
                with patch.dict(os.environ, GITHUB_EVENT_NAME='pull_request'):
                    with self.assertRaises(ValueError):
                        delivery.stage_path()
                    with self.assertRaises(ValueError):
                        age_tool.cache_root()

    def fixtures(self):
        needs = {name: dict(result="success", outputs={}) for name in
                 ("identity", "mac-owner", "build", "build-windows", "native-sdk",
                  "regression-proof", "release-conformance", "protocol-candidate")}
        needs["identity"]["outputs"] = dict(include_mcp=str(delivery.include_mcp()).lower())
        needs["regression-proof"]["outputs"]["evidence"] = "common:" + PROOF
        needs["native-sdk"]["outputs"].update(validation=PROOF, semantic="success", ios_device="11",
                                                ios_simulator="12", adapter="13", android_arm="14", android_x64="15")
        build = candidate.read_identity(candidate.ROOT)
        for i, (role, files) in enumerate(delivery.delivery_roles().items(), 1):
            job = {"web": "build", "apple": "native-sdk"}.get(role, "build-windows")
            graphs = dict.fromkeys(candidate.NATIVE if role == "apple" else [role], "f"*64)
            item = dict(delivery.identity(), role=role, graphs=graphs, contract=candidate.contract(role),
                        digests=dict.fromkeys(files, "a"*64))
            if role == "windows":
                item["authenticode"] = "verified"
            needs[job]["outputs"].update({role: json.dumps(item), role + "_packet": str(i)+":"+str(i)*64})
        return needs

    def test_exact_scope_and_no_untrusted_source(self):
        for plan in (set(), {"mcp"}, {"mcp", "unsignedWindows"}):
            with self.subTest(plan=plan), patch.object(delivery, "release_plan", return_value=plan):
                needs = self.fixtures()
                self.assertEqual(candidate.validate_receipts(needs, ENV), PROOF)
                for key, value in (("GITHUB_RUN_ID", "7"), ("GITHUB_SHA", "b"*40), ("GITHUB_REF", "refs/tags/v0.0.1"),
                                   ("GITHUB_REF_PROTECTED", "false"), ("GITHUB_RUN_ATTEMPT", "2"),
                                   ("GITHUB_EVENT_NAME", "pull_request"), ("AXIOM_BUILD_NUMBER", "0"),
                                   ("GITHUB_REPOSITORY_ID", "1"), ("GITHUB_WORKFLOW_REF", "other"),
                                   ("RUNNER_ENVIRONMENT", "self-hosted")):
                    with self.assertRaises(ValueError):
                        candidate.validate_receipts(needs, ENV | {key: value})
                for job in needs:
                    for state in ("failure", "skipped", "cancelled"):
                        with self.assertRaises(ValueError):
                            candidate.validate_receipts(needs | {job: {"result": state}}, ENV)

    @patch.object(delivery, "release_plan", return_value=set())
    def test_missing_duplicate_foreign_and_repackaged(self, _):
        needs = self.fixtures()
        for job, field, wrong in (("native-sdk", "adapter", "11"), ("native-sdk", "semantic", "skipped"),
                                  ("native-sdk", "validation", ""), ("build", "web_packet", "1:bad"),
                                  ("build", "web_packet", needs["native-sdk"]["outputs"]["apple_packet"]),
                                  ("regression-proof", "evidence", PROOF), ("identity", "include_mcp", "")):
            bad = deepcopy(needs)
            bad[job]["outputs"][field] = wrong
            with self.assertRaises(ValueError):
                candidate.validate_receipts(bad, ENV)
        for key, value in (("run", "1"), ("revision", "b"*40), ("role", "web"), ("buildNumber", 0),
                           ("sdk_version", "2.0.0.0"), ("contract", candidate.contract("apple")),
                           ("graphs", {"windows": "invalid"}), ("digests", {}), ("authenticode", "not-performed")):
            bad = deepcopy(needs)
            out = bad["build-windows"]["outputs"]
            out["windows"] = json.dumps(json.loads(out["windows"]) | {key: value})
            with self.assertRaises(ValueError):
                candidate.validate_receipts(bad, ENV)

    def test_graph_backend_target_and_build_are_measured(self):
        with TemporaryDirectory() as d:
            path = Path(d)
            build = candidate.read_identity(candidate.ROOT)
            (path / "axiom-sdk-version.json").write_text(json.dumps(build))
            graph = dict(CMAKE_BUILD_TYPE="Release", CMAKE_GENERATOR="Ninja", AXIOM_BUILD_NUMBER="123",
                         AXIOM_ENABLE_NEARHUB_IMPORT="ON", CANVAS_RENDER_ENABLE_SKIA_HEADLESS="ON",
                         CANVAS_SEMANTIC_ENABLE_PROTOBUF="ON", CMAKE_MSVC_RUNTIME_LIBRARY="MultiThreaded",
                         AXIOM_BUILD_WINDOWS_SDK="ON", AXIOM_BUILD_NATIVE_SDK="ON",
                         CMAKE_CXX_COMPILER="C:/MSVC/14.51.1/bin/Hostx64/x64/cl.exe")
            def write(values):
                (path / "CMakeCache.txt").write_text("".join(f"{k}:STRING={v}\n" for k, v in values.items()))
            write(graph)
            self.assertTrue(candidate.check_graph(path, "windows", build))
            for key, value in (("CMAKE_CXX_COMPILER", "C:/MSVC/14.51.1/bin/Hostx64/arm64/cl.exe"),
                               ("AXIOM_BUILD_NUMBER", "122"), ("CMAKE_BUILD_TYPE", "Debug"),
                               ("CMAKE_MSVC_RUNTIME_LIBRARY", "MultiThreadedDLL")):
                write(graph | {key: value})
                with self.assertRaises(ValueError):
                    candidate.check_graph(path, "windows", build)

    def test_cross_target_evidence_includes_compiler_and_abi(self):
        with TemporaryDirectory() as d:
            root = Path(d)
            build = candidate.read_identity(candidate.ROOT)
            (root / "axiom-sdk-version.json").write_text(json.dumps(build))
            graph = dict(CMAKE_BUILD_TYPE="Release", CMAKE_GENERATOR="Ninja", AXIOM_BUILD_NUMBER="123",
                         AXIOM_ENABLE_NEARHUB_IMPORT="ON", CANVAS_RENDER_ENABLE_SKIA_HEADLESS="ON",
                         CANVAS_SEMANTIC_ENABLE_PROTOBUF="ON", AXIOM_BUILD_NATIVE_SDK="ON")
            def check(target, **options):
                settings = graph | options
                (root / "CMakeCache.txt").write_text("".join(f"{k}:STRING={v}\n" for k, v in settings.items()))
                return candidate.check_graph(root, target, build)
            ios = dict(CMAKE_CXX_COMPILER="/usr/bin/clang++", CMAKE_OSX_ARCHITECTURES="arm64",
                       CMAKE_OSX_SYSROOT="iphoneos", CMAKE_OSX_DEPLOYMENT_TARGET="17.0")
            check("ios-arm64", **ios)
            with self.assertRaises(ValueError):
                check("ios-simulator-arm64", **ios)
            android = dict(ANDROID_ABI="arm64-v8a", ANDROID_STL="c++_static", ANDROID_PLATFORM="android-26",
                           CMAKE_TOOLCHAIN_FILE=str(root / "build/cmake/android.toolchain.cmake"))
            version = candidate.contract("apple")["toolchain"]["ndk"]
            (root / "source.properties").write_text("Pkg.Revision = " + version)
            check("android-arm64-v8a", **android)
            with self.assertRaises(ValueError):
                check("android-x86_64", **android)
            (root / "source.properties").write_text("Pkg.Revision = 1")
            with self.assertRaises(ValueError):
                check("android-arm64-v8a", **android)
            emsdk = root / "upstream/emscripten"
            emsdk.mkdir(parents=True)
            web = dict(AXIOM_BUILD_JS_SDK="ON", AXIOM_CPU_PENDING_ERASE="ON",
                       CMAKE_TOOLCHAIN_FILE=str(emsdk / "cmake/Modules/Platform/Emscripten.cmake"))
            (emsdk / "emscripten-version.txt").write_text(json.dumps(candidate.contract("web")["toolchain"]["emscripten"]))
            check("web", **web)
            (emsdk / "emscripten-version.txt").write_text('"other"')
            with self.assertRaises(ValueError):
                check("web", **web)

    def test_windows_production_uses_one_graph_and_distinct_staged_bindings(self):
        from tools.release import build_native_sdk, build_preview as preview
        with ExitStack() as stack:
            tmp = Path(stack.enter_context(TemporaryDirectory()))
            output, native = tmp / "build", tmp / "native"
            archive = tmp / "sdk.zip"
            with zipfile.ZipFile(archive, "w") as z:
                z.writestr("bin/axiom.dll", b"consumer")
            facts = tmp / "facts.json"
            facts.write_text(json.dumps(dict(environment=dict(AXIOM_PROTOC=str(tmp),
                                                                AXIOM_SEMANTIC_RUNTIME_ROOT=str(tmp)))))
            args = ["build_preview.py", "--platform", "windows", "--facts", str(facts), "--skia", str(tmp),
                    "--build", str(output), "--native-install", str(native), "--revision", SHA, "--output", str(tmp)]
            stack.enter_context(patch.object(sys, "argv", args))
            stack.enter_context(patch.object(preview.subprocess, "check_output", side_effect=[SHA, ""]))
            stack.enter_context(patch.object(preview, "consumer_cmake_arguments", return_value=[]))
            stack.enter_context(patch.object(preview.ET, "parse"))
            for name in ("stage_external_fonts", "check_windows_tests", "check_windows_consumers", "sha256"):
                stack.enter_context(patch.object(preview, name))
            install = stack.enter_context(patch.object(build_native_sdk, "finish_install"))
            stack.enter_context(patch.object(preview, "build_consumer_assets", return_value=[archive]))
            run = stack.enter_context(patch.object(preview, "run"))
            preview.main()
            commands = [c.args[0] for c in run.call_args_list]
            configure, = [c for c in commands if c[:2] == ["cmake", "-S"]]
            self.assertIn("-DAXIOM_BUILD_NATIVE_SDK=ON", configure)
            self.assertIn("-DAXIOM_BUILD_WINDOWS_SDK=ON", configure)
            build, = [c for c in commands if c[:2] == ["cmake", "--build"]]
            self.assertTrue({"axiom_sdk", "axiom_native"} <= set(build))
            components = {c[4]: c[-1] for c in commands if c[:2] == ["cmake", "--install"]}
            self.assertEqual(set(components), {"AxiomSDK", "AxiomNative"})
            self.assertNotEqual(*components.values())
            install.assert_called_once_with("windows-x64", native.resolve(), True, False)
            self.assertEqual(sum("run_external.py" in str(c) for c in commands), 2)
