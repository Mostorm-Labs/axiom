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
        self.assertEqual(classify(remote), {"windows_remote", "rn"})
        self.assertEqual(classify(remote + ["demos/react-native/hosts/.gitignore"]), {"docs", "windows_remote", "rn"})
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

    def test_event_and_dependencies(self):
        gate = (WORKFLOWS / "pr-gate.yml").read_text()
        p1 = (WORKFLOWS / "p1-windows-native.yml").read_text()
        for text in (gate, p1):
            self.assertIn("ready_for_review", text)
            self.assertIn("github.event.pull_request.draft", text)
            self.assertNotIn("pull_request_target", text)
            self.assertNotIn(": write", text)
        self.assertNotIn("'packages/axiom-mcp/**'", p1)
        self.assertIn("live-rpc.ts", p1)
        self.assertIn("hosts/windows/**", p1)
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
