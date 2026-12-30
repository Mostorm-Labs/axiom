"""Routing and evidence regression cases for the PR entry points."""
import json
from pathlib import Path
import subprocess
import unittest
from unittest.mock import patch

from tools.ci.classify import classify, CORE, LANES, routing_changes, VERIFY_NATIVE
from tools.ci.pr_gate import check
from tools.ci.test_pr_gate import ENV, combined
from tools.ci import version_scope as version

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"


class ScopeTests(unittest.TestCase):
    def test_version_sync_allows_monotonic_semver_only(self):
        for candidate in ("2.12.3", "2.13.0", "3.0.0", "2.12.2"):
            self.assertEqual(version.patch_pair("2.12.2", candidate), ("2.12.2", candidate))
        for candidate in ("2.12.1", "02.13.0", "3.0.0-rc1"):
            with self.assertRaises(ValueError):
                version.patch_pair("2.12.2", candidate)

    def test_historical_scope_preserves_original_patch_only_rule(self):
        for candidate in ('2.12.2', '2.12.3'):
            self.assertEqual(version.patch_pair('2.12.2', candidate, patch_only=True), ('2.12.2', candidate))
        for candidate in ('2.13.0', '3.0.0', '2.12.4', '2.12.1'):
            with self.subTest(candidate=candidate), self.assertRaises(ValueError):
                version.patch_pair('2.12.2', candidate, patch_only=True)
        self.assertEqual(version.patch_pair('2.12.2', '3.0.0'), ('2.12.2', '3.0.0'))

    def test_routing_union(self):
        remote = ["tools/windows-remote/build_rnw.ps1", "tools/release/tests/test_windows_remote_package.py"]
        self.assertEqual(classify(remote), {"windows_remote", "rn", "rnw"})
        self.assertEqual(classify(remote + ["demos/react-native/hosts/.gitignore"]), {"docs", "windows_remote", "rn", "rnw"})
        self.assertEqual(classify(remote + ["unknown"]), {"windows_remote", "rn", "rnw", "web"})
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

    def version_fixture(self):
        # Model a base where both products are synchronized, independently of
        # whether the checked-out SDK is ahead of the standalone MCP lock.
        old = {p: (ROOT / p).read_text() for p in version.CANDIDATES}
        def bump(path):
            value = json.loads(old[path])["version"]
            prefix, number = value.rsplit(".", 1)
            return value, prefix + "." + str(int(number)+1)
        sdk, mcp = bump(version.VERSION), bump(version.MCP + "package.json")
        old[version.PLAN] = json.dumps({"reactNative": sdk[0], "unsignedWindows": sdk[0]}, indent=2) + "\n"
        for path in (version.MCP + "package.json", version.MCP + "package-lock.json"):
            data = json.loads(old[path])
            root = data.get("packages", {}).get("", data)
            root["dependencies"][version.WEB] = "^" + sdk[0]
            if "packages" in data:
                data["packages"]["node_modules/" + version.WEB]["version"] = sdk[0]
            old[path] = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
        for path in version.README:
            old[path] = "SDK " + sdk[0] + " MCP " + mcp[0]
        return old, sdk, mcp

    def test_version_requires_exact_reconstruction(self):
        old, sdk, mcp = self.version_fixture()
        paths = version.SDK | version.SERVER | version.README
        new = {p: version.render(p, old[p], sdk, mcp) for p in paths}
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

    def test_sdk_and_mcp_can_bump_independently(self):
        old, sdk, mcp = self.version_fixture()
        browser = version.MCP + "test/headless-browser.test.mjs"
        for files, left, right in (
                (version.SDK | version.HOSTS.keys() | {browser}, sdk, (mcp[0], mcp[0])),
                (version.SERVER - {browser}, (sdk[0], sdk[0]), mcp)):
            new = old | {p: version.render(p, old[p], left, right) for p in files}
            tree = b"100644 blob a\tx\0" * len(files)
            with patch.object(version, "blob", side_effect=lambda ref, p: (old if ref == "a" else new)[p]), \
                    patch("subprocess.check_output", return_value=tree):
                self.assertTrue(version.synchronized(files, "a", "b"))
                with patch("subprocess.check_output", return_value=tree.replace(b"100644", b"100755", 1)):
                    self.assertFalse(version.synchronized(files, "a", "b"))

    def test_version_metadata_can_be_subtracted_from_a_mixed_diff(self):
        paths = version.CANDIDATES
        old, sdk, mcp = self.version_fixture()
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

    def test_changed_plan_requires_release_contract(self):
        old, sdk, mcp = self.version_fixture()
        paths = version.SDK | version.HOSTS.keys() | {version.PLAN}
        new = old | {p: version.render(p, old[p], sdk, (mcp[0], mcp[0])) for p in paths}
        new[version.PLAN] = json.dumps({"unsignedWindows": sdk[1]}, indent=2) + "\n"
        tree = b"100644 blob a\tx\0" * len(paths)
        with patch.object(version, "blob", side_effect=lambda ref, p: (old if ref == "a" else new)[p]), \
                patch("subprocess.check_output", return_value=tree):
            self.assertFalse(version.reconstructed(paths, "a", "b"))
            self.assertTrue({"release", "rn"} <= classify([version.PLAN]))
            new[version.PLAN] = "{}\n"
            self.assertFalse(version.reconstructed(paths, "a", "b"))

    def test_only_a_pure_added_server_check_can_narrow_the_hosted_workflow(self):
        from tools.ci.classify import server_checks_only
        workflow, validator = ".github/workflows/pr-mac.yml", "tools/ci/pr_mac.py"
        paths = {workflow, validator, "verification/sdk_js/test_server.py"}
        head = {p: (ROOT / p).read_text() for p in (workflow, validator)}
        # Historical additive route only. Today's split must not match it.
        actual = head[workflow]
        begin = actual.index("      - name: Require the Linux installed Web checks")
        end = actual.index("      - id: build", begin)
        legacy = """      - name: Check standalone Web server startup and serve the installed SDK
        id: server
        if: \"!cancelled() && steps.install.outcome == 'success'\"
        env:
          PYTHONUTF8: '1'
        run: |
          python -m unittest verification.sdk_js.test_server -v
          python tools/release/demo_package.py --web-sdk packages/axiom-mcp/node_modules/@mostorm/axiom --output out/ci-web-demo
          python verification/sdk_js/test_server.py --demo out/ci-web-demo
"""
        head[workflow] = actual[:begin] + legacy + actual[end:]
        old = head.copy()
        end = begin + len(legacy)
        old[workflow] = head[workflow][:begin] + head[workflow][end:].replace("steps.server.", "steps.install.", 1)
        old[validator] = head[validator].replace('"install", "server", "build"', '"install", "build"')
        with patch.object(version, "blob", side_effect=lambda ref,p: (old if ref == "a" else head)[p]):
            self.assertEqual(server_checks_only(paths, "a", "b"), {workflow, validator})
            with patch.dict(head, {workflow: actual}):
                self.assertFalse(server_checks_only(paths, "a", "b"))
            for name in head:
                with patch.dict(head, {name: head[name] + "\nextra: true\n"}):
                    self.assertFalse(server_checks_only(paths, "a", "b"))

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
            self.assertEqual(set(result["selected"]), {"web"})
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
        self.assertFalse(check(["mcp"], needs, ENV))
        needs = combined(["mcp", "windows"])
        self.assertTrue(check(["mcp"], needs, ENV))
        self.assertFalse(check([], needs, ENV))
        for result in ("skipped", "cancelled", "failure", "success"):
            needs["win_sdk"] = {"result": result}
            self.assertEqual(check(["mcp", "windows"], needs, ENV), result == "success")

    def test_hosted_apple_without_decision(self):
        script = (WORKFLOWS / "pr-apple-check.yml").read_text().rsplit("run: |", 1)[1]
        for role, key in (("mac_host", "DARWIN"), ("adapter", "ADAPTER"), ("macos-arm64", "NATIVE")):
            env = dict(ROLE=role, BUNDLED="false", REVIEWED="false", DECISION="skipped",
                       DARWIN="skipped", ADAPTER="skipped", NATIVE="skipped")
            for status in ("success", "skipped", "failure", "cancelled"):
                result = subprocess.run(["/bin/bash", "-ec", script], env=env | {key: status})
                self.assertEqual(result.returncode == 0, status == "success")
