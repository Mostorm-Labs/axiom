"""Replay protected regression and final-byte receipts without online authority."""
from copy import deepcopy
import json
import os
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

    def fixtures(self):
        needs = {name: dict(result="success", outputs={}) for name in
                 ("identity", "mac-owner", "build", "build-windows", "react-native",
                  "regression-proof", "release-conformance", "protocol-candidate")}
        needs["identity"]["outputs"] = dict(include_rn=str(delivery.include_rn()).lower(),
                                            include_mcp=str(delivery.include_mcp()).lower())
        needs["regression-proof"]["outputs"]["evidence"] = "common:" + PROOF
        needs["react-native"]["outputs"].update(validation=PROOF, semantic="success", ios_device="11",
                                                ios_simulator="12", adapter="13", android_arm="14", android_x64="15")
        build = candidate.read_identity(candidate.ROOT)
        for i, (role, files) in enumerate(delivery.delivery_roles().items(), 1):
            job = {"web": "build", "apple": "react-native"}.get(role, "build-windows")
            graphs = dict.fromkeys(candidate.NATIVE if role == "apple" else [role], "f"*64)
            item = dict(delivery.identity(), role=role, graphs=graphs, contract=candidate.contract(role),
                        digests=dict.fromkeys(files | delivery.rn_names(role, build).keys(), "a"*64))
            if role in ("windows", "winrn"):
                item["authenticode"] = "not-performed" if delivery.unsigned_windows_tag() else "verified"
            needs[job]["outputs"].update({role: json.dumps(item), role + "_packet": str(i)+":"+str(i)*64})
        return needs

    def test_exact_scope_and_no_untrusted_source(self):
        for plan in (set(), {"mcp"}, {"reactNative"}, {"mcp", "reactNative", "unsignedWindows"}):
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

    @patch.object(delivery, "release_plan", return_value={"reactNative"})
    def test_missing_duplicate_foreign_and_repackaged(self, _):
        needs = self.fixtures()
        for job, field, wrong in (("react-native", "adapter", "11"), ("react-native", "semantic", "skipped"),
                                  ("react-native", "validation", ""), ("build", "web_packet", "1:bad"),
                                  ("build", "web_packet", needs["react-native"]["outputs"]["apple_packet"]),
                                  ("regression-proof", "evidence", PROOF), ("identity", "include_mcp", "")):
            bad = deepcopy(needs)
            bad[job]["outputs"][field] = wrong
            with self.assertRaises(ValueError):
                candidate.validate_receipts(bad, ENV)
        for key, value in (("run", "1"), ("revision", "b"*40), ("role", "web"), ("buildNumber", 0),
                           ("sdk_version", "2.0.0.0"), ("contract", candidate.contract("apple")),
                           ("graphs", {"windows": "b"*64}), ("digests", {}), ("authenticode", "invalid")):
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
            self.assertEqual(candidate.check_graph(path, "windows", build), candidate.check_graph(path, "winrn", build))
            for key, value in (("CMAKE_CXX_COMPILER", "C:/MSVC/14.51.1/bin/Hostx64/arm64/cl.exe"),
                               ("AXIOM_BUILD_NUMBER", "122"), ("CMAKE_BUILD_TYPE", "Debug"),
                               ("AXIOM_BUILD_NATIVE_SDK", "OFF"), ("CMAKE_MSVC_RUNTIME_LIBRARY", "MultiThreadedDLL")):
                write(graph | {key: value})
                with self.assertRaises(ValueError):
                    candidate.check_graph(path, "winrn", build)
