"""Routing and evidence regression cases for the PR entry points."""
import json
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

from tools.ci.classify import classify, CORE, LANES, routing_changes, VERIFY_NATIVE
from tools.ci.pr_gate import check
from tools.ci import version_scope as version

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"


class ScopeTests(unittest.TestCase):
    def test_routing_union(self):
        remote = ["tools/windows-remote/build_rnw.ps1", "tools/release/tests/test_windows_remote_package.py"]
        self.assertEqual(classify(remote), {"windows_remote", "rn", "rnw"})
        self.assertEqual(classify(remote + ["demos/react-native/hosts/.gitignore"]), {"docs", "windows_remote", "rn", "rnw"})
        self.assertEqual(classify(remote + ["unknown"]), LANES)
        self.assertTrue(CORE <= classify(remote + ["sdk/windows/include/axiom/api.h"]))
        self.assertEqual(classify(["tools/skia/tests/test_consumer.py"]), {"skia_tests"})
        self.assertTrue(CORE | {"skia_producer"} <= classify(["r1-full-skia-sdk.lock.json"]))
        self.assertEqual(classify(["verification/w12-sessions/owner-authorization.test.mjs",
                                   "packages/axiom-mcp/headless/owner.mjs"]), {"headless"})
        self.assertEqual(classify(["tools/axiom-cli/core/windows_io.cpp"]), {"cli"})
        self.assertEqual(classify(["demos/react-native/src/pen-rack.tsx"]), {"rn"})
        self.assertEqual(classify(["packages/axiom-mcp/README.md"]), {"docs"})

    def test_mixed_supply_changes(self):
        from tools.ci.skia_selection import selection
        from tools.ci.check_skia_result import check as require
        lock = "r1-full-skia-sdk.lock.json"
        self.assertEqual(selection([lock], None, None)["mode"], "consumer")
        result = selection([lock, "tools/skia/build.py"], None, None)
        self.assertTrue(result["desktop"])
        self.assertEqual(result["mode"], "both")
        self.assertTrue(require("both", "success", "success", "success"))
        for missing in ("failure", "skipped", "cancelled"):
            self.assertFalse(require("both", "success", missing, "success"))
            self.assertFalse(require("both", "success", "success", missing))

    def test_mac_authorization_only(self):
        old = b"                and env.get('RUNNER_NAME') in ('old-02', 'old-03')\ncompile()\n"
        for extra in (b"", b"changed()"):
            with patch("tools.ci.classify.subprocess.check_output",
                       side_effect=[old, old.replace(b"old-", b"new-") + extra]):
                files = [VERIFY_NATIVE, ".github/routing/pr-build.sh"]
                selected = classify(files, routing_only=routing_changes(files, "a", "b"))
                if extra:
                    self.assertTrue(CORE <= selected)
                else:
                    self.assertEqual(selected, {"apple", "macos", "mac_host", "ci"})

    def test_version_requires_exact_reconstruction(self):
        paths = version.SDK | version.SERVER | version.README
        old = {p: (ROOT / p).read_text() for p in paths}
        new = old.copy()
        for path in ("sdk/version.json", version.MCP + "package.json"):
            value = json.loads(old[path])["version"]
            prefix, patch_number = value.rsplit(".", 1)
            new = {p: text.replace(value, prefix + "." + str(int(patch_number)+1)) for p, text in new.items()}
        tree = b"100644 blob a\tx\0" * len(paths)
        with patch.object(version, "blob", side_effect=lambda ref, p: (old if ref == "a" else new)[p]), \
                patch("subprocess.check_output", return_value=tree):
            self.assertTrue(version.synchronized(paths, "a", "b"))
            self.assertFalse(version.synchronized(paths | {"engine.cpp"}, "a", "b"))
            for path in ("sdk/api/axiom.d.mts", "sdk/version.json", version.MCP+"src/server.ts",
                         version.MCP+"package-lock.json"):
                saved = new[path]
                new[path] += "\nexport function unexpected() {}"
                self.assertFalse(version.synchronized(paths, "a", "b"))
                new[path] = saved

    def test_version_metadata_can_be_subtracted_from_a_mixed_diff(self):
        paths = version.CANDIDATES
        old = {p: (ROOT / p).read_text() for p in paths}
        def bump(path):
            value = json.loads(old[path])["version"]
            prefix, number = value.rsplit(".", 1)
            return value, prefix + "." + str(int(number)+1)
        sdk, mcp = bump(version.VERSION), bump(version.MCP + "package.json")
        new = {p: version.render(p, text, sdk, mcp) for p, text in old.items()}
        for path in version.HOSTS:
            # Some external dependencies even share the old MCP version.
            self.assertEqual(json.loads(old[path])["packages"]["node_modules/react"],
                             json.loads(new[path])["packages"]["node_modules/react"])
        tree = b"100644 blob a\tx\0" * len(paths)
        with patch.object(version, "blob", side_effect=lambda ref, p: (old if ref == "a" else new)[p]), \
                patch("subprocess.check_output", return_value=tree):
            self.assertEqual(version.reconstructed(paths | {"sdk/windows/api.cpp"}, "a", "b"), paths)
            for path, before, after in [
                (version.MCP + "package-lock.json", '"integrity": "', '"integrity": "z'),
                (version.MCP + "package-lock.json", '"resolved": "', '"resolved": "other'),
                ("demos/react-native/hosts/windows/package-lock.json", '"version": "', '"version": "1.'),
                ("demos/react-native/hosts/ios/package-lock.json", '"integrity": "', '"integrity": "x'),
                ("sdk/web/package.json", '"nearhubLegacyImport": true', '"nearhubLegacyImport": false'),
                ("sdk/api/axiom.d.mts", "readonly", "volatile"),
                (version.PLAN, "unsignedWindows", "mcp"),
                (version.MCP + "src/server.ts", "new McpServer", "new OtherServer"),
            ]:
                with self.subTest(path=path):
                    saved = new[path]
                    new[path] = saved.replace(before, after, 1)
                    self.assertNotEqual(saved, new[path])
                    self.assertFalse(version.reconstructed(paths, "a", "b"))
                    new[path] = saved

    def test_server_and_independent_rnw_are_consumer_specific(self):
        from tools.ci.classify import plan
        for path in ("demos/web/serve.py", "verification/sdk_js/test_server.py"):
            self.assertEqual(classify([path]), {"web", "web_server"})
        self.assertEqual(classify(["demos/react-native/hosts/ios/package-lock.json"]), {"rn", "apple"})
        for path in ("demos/react-native/hosts/windows/package-lock.json", "packages/axiom-mcp/src/live-rpc.ts",
                     "sdk/native/src/native_api.cpp", "runtime/scene/engine.cpp"):
            self.assertIn("rnw", classify([path]))
        for path in ("sdk/android/a.cpp", "sdk/ios/a.cpp", "sdk/macos/a.cpp",
                     "tools/release/web_first.py", "packages/axiom-mcp/src/server.ts"):
            self.assertNotIn("rnw", classify([path]))
        with patch("tools.ci.classify.find_merge_base", side_effect=ValueError("missing evidence")):
            result = plan("base", "head")
            self.assertEqual(set(result["selected"]), LANES)
            self.assertIn("incomplete", result["reasons"][0]["rule"])

    def test_event_and_dependencies(self):
        gate = (WORKFLOWS / "pr-gate.yml").read_text()
        p1 = (WORKFLOWS / "p1-windows-native.yml").read_text()
        for text in (gate, p1):

            self.assertIn("github.event.pull_request.draft", text)
            self.assertNotIn("pull_request_target", text)
            self.assertNotIn(": write", text)
        self.assertNotIn("'packages/axiom-mcp/**'", p1)
        self.assertIn("ready_for_review", gate)
        self.assertIn("workflow_call:", p1)
        self.assertNotIn("paths:", p1)
        self.assertIn("uses: ./.github/workflows/p1-windows-native.yml", gate)
        self.assertIn("contains(fromJSON(needs.classify.outputs.selected), 'rnw')", gate)
        self.assertIn("--native-install out/p1-native-install", p1)
        self.assertIn("needs: [classify, sdk]", gate)
        self.assertIn("platforms: '[\"web\"]'", gate)
        needs = {name: {"result": "success"} for name in ("classify", "sdk", "mcp", "windows_adapter")}
        self.assertTrue(check(["mcp"], needs))
        self.assertFalse(check([], needs))
        for result in ("skipped", "cancelled", "failure", "success"):
            needs["win_sdk"] = {"result": result}
            self.assertEqual(check(["mcp", "windows"], needs), result == "success")

    def test_hosted_apple_without_decision(self):
        script = (WORKFLOWS / "pr-apple-check.yml").read_text().rsplit("run: |", 1)[1]
        for role, key in (("mac_host", "DARWIN"), ("adapter", "ADAPTER"), ("macos-arm64", "NATIVE")):
            env = dict(ROLE=role, BUNDLED="false", REVIEWED="false", DECISION="skipped",
                       DARWIN="skipped", ADAPTER="skipped", NATIVE="skipped")
            for status in ("success", "skipped", "failure", "cancelled"):
                result = subprocess.run(["/bin/bash", "-ec", script], env=env | {key: status})
                self.assertEqual(result.returncode == 0, status == "success")
