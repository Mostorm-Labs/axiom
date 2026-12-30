import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.ci.classify import (
    CORE, LANES, WEB, RN_RELEASE, SDK_RELEASE, changed_paths, classify, gate, routing_changes,
)


class ClassificationTests(unittest.TestCase):
    def test_unknown_paths_fall_back_to_web_and_keep_known_lanes(self):
        self.assertEqual(classify(["unknown-file.xyz"]), {"web"})
        self.assertEqual(classify(["unknown-file.xyz", "sdk/react-native-ios/package.json"]),
                         {"web", "apple", "rn"})
        self.assertEqual(classify([]), {"web"})

    def test_incomplete_diff_plan_falls_back_to_web(self):
        from tools.ci.classify import plan
        with patch("tools.ci.classify.find_merge_base", side_effect=ValueError("missing")):
            self.assertEqual(plan("base", "head", 2)["selected"], ["web"])

    def test_reproduced_version_metadata_selects_only_web(self):
        from tools.ci.classify import plan
        paths = ["sdk/version.json", "sdk/web/package.json"]
        with patch("tools.ci.classify.find_merge_base", return_value="ancestor"), \
             patch("tools.ci.classify.diff_paths", return_value=paths), \
             patch("tools.ci.classify.routing_changes", return_value=set()), \
             patch("tools.ci.version_scope.reconstructed", return_value=set(paths)), \
             patch("tools.ci.classify.server_checks_only", return_value=set()):
            self.assertEqual(plan("base", "head", 2)["selected"], ["web"])

    def test_matrix_and_union(self):
        for path, expected in [("docs/readme.md", {"docs"}),
                               ("skills/example/SKILL.md", {"skill"}),
                               ("plugins/example/a", {"plugin"}),
                               ("packages/axiom-mcp/src/a", {"mcp"}),
                               ("sdk/protocol/index.mjs", {"protocol_package"}),
                               ("sdk/web/a", {"web", "plugin", "mcp"}),
                               ("sdk/react-native-macos/package.json", {"macos", "rn"}),
                               ("runtime/platform/macos/presenter.cpp", {"macos", "rn"}),
                               ("sdk/react-native-ios/package.json", {"apple", "rn"}),
                               ("runtime/platform/apple/surface.cpp", {"apple", "macos", "rn"}),
                               ("runtime/interaction/a.cpp", CORE),
                               (".github/workflows/a.yml", CORE | {"ci", "infrastructure"}),
                               ("sdk/windows/include/axiom/api.h", CORE),
                               ("schema/axiom/v1/a.proto", CORE | {"protocol_package"})]:
            with self.subTest(path=path):
                self.assertEqual(classify([path]), expected)
        self.assertEqual(classify(["docs/a", "sdk/web/a"]), WEB | {"docs"})
        self.assertEqual(classify(["sdk/react-native-macos/a", "sdk/react-native-ios/b"]), {"macos", "rn", "apple"})

    def test_hosted_mac_bundle_exercises_all_affected_consumers(self):
        for path in (".github/workflows/pr-mac.yml", "tools/ci/pr_mac.py"):
            self.assertEqual(classify([path]), {"ci", "mac_host", "macos", "apple", "headless", "web", "mcp"})

    def test_mac_consumer_path_exercises_both_producers(self):
        self.assertEqual(classify(["tools/ci/headless_native.py"]),
                         {"ci", "macos", "headless", "web", "mcp"})
        self.assertEqual(classify(["sdk/macos/a", "verification/w5-headless/b"]),
                         {"macos", "rn", "headless"})

    def test_scoped_ci_inputs(self):
        self.assertEqual(classify([".github/routing/README.md"]), {"docs"})
        self.assertEqual(classify(["tools/ci/test_native_verification.py"]), {"ci"})
        self.assertEqual(classify([".github/workflows/sdk-preview-release.yml"]),
                         {"ci", "release"})

    def test_planning_inputs_do_not_absorb_executors_or_unknown_files(self):
        planner = "tools/ci/impact.py"
        for path, expected in (
            ("tools/ci/pr_mac.py", {"ci", "mac_host", "macos", "apple", "headless", "mcp", "web"}),
            ("tools/ci/web_server.py", {"ci", "web", "web_server"}),
            ("tools/ci/headless_native.py", {"ci", "macos", "headless", "mcp", "web"}),
            ("tools/ci/verify_native_sdk.py", CORE | {"ci", "infrastructure"}),
            ("tools/ci/policy/new.py", CORE | {"ci", "infrastructure"}),
            ("tools/ci/policy/mode.sh", CORE | {"ci", "infrastructure"}),
            ("tools/ci/other.py", CORE | {"ci", "infrastructure"}),
            ("CMakeLists.txt", CORE | {"ci"}),
            ("unknown/tool", {"ci", "web"}),
        ):
            with self.subTest(path=path):
                self.assertEqual(classify([planner, path]), expected)

    def test_release_scope_retains_native_consumers_and_union(self):
        for name in ("sdk/release-plan.json", "tools/release/rn_publish.py", "tools/release/rn_demo.py"):
            self.assertEqual(classify([name]), {"ci", "release", "rn"})
            self.assertEqual(classify([name, "sdk/react-native-ios/package.json"]),
                             {"ci", "release", "rn", "apple"})
        for name in ("registry_receipt.py", "exchange.py", "web_first.py"):
            self.assertEqual(classify(["tools/release/" + name]), {"ci", "release"})

    def test_parent_liveness_scope(self):
        # #228 added a timeout and polling inside &parent alongside its Node test.
        paths = [RN_RELEASE, "tools/release/tests/parent-read.test.cjs"]
        old = (b"      - &parent\n        name: Verify parent and runner before checkout\n"
               b"        with:\n          script: |\n            readParent()\n"
               b"      - name: Package\n        run: pack\n")
        new = old.replace(b"        with:", b"        timeout-minutes: 3\n        with:").replace(
            b"readParent()", b"while (queued) await readParent()")
        for change, expected in [(new, {"ci"}), (new.replace(b"pack", b"publish"), {"ci", "release"}),
                                 (new + b"      - run: publish\n", {"ci", "release"}),
                                 (new.replace(b"&parent", b"&other"), {"ci", "release"})]:
            with patch("tools.ci.classify.subprocess.check_output", side_effect=[old, change]):
                identities = routing_changes(paths, "base", "head")
            self.assertEqual(classify(paths, routing_only=identities), expected)
            self.assertEqual(classify(paths + ["sdk/android/a", "docs/a"], routing_only=identities),
                             expected | {"docs", "android", "rn"})
        self.assertEqual(classify(paths), {"ci", "release"})

    def test_release_and_platform_union(self):
        for path in (SDK_RELEASE, "tools/release/npm_publish.py", "tools/release/tests/test_mcp_package.py"):
            self.assertEqual(classify([path, "sdk/web/a"]), WEB | {"release", "ci"})
        self.assertEqual(classify([".github/routing/sdk_route.py", "sdk/windows/src/a"]), {"ci", "windows", "rn", "rnw"})
        self.assertEqual(classify([".github/workflows/pr-gate.yml", "tools/ci/pr_gate.py"]), {"ci"})

    def test_main_routing_preserves_regression_jobs(self):
        path = ".github/workflows/main-regression.yml"
        old = b"  route_mac:\n    timeout-minutes: 175\n  web:\n    needs: route_mac\n"
        new = old.replace(b"175", b"180")
        for change, narrow in [(new, True), (new.replace(b"needs: route_mac", b"needs: route_win"), False)]:
            with patch("tools.ci.classify.subprocess.check_output", side_effect=[old, change]):
                routing = routing_changes([path], "base", "head")
            selected = classify([path], routing_only=routing)
            self.assertEqual(selected, {"ci"} if narrow else CORE | {"ci", "infrastructure"})

    def test_main_runner_scope(self):
        common = [".github/routing/README.md", ".github/routing/mac-tools.sh",
                  ".github/routing/main-route.test.cjs", ".github/workflows/main-local-mac.yml"]
        for extras in (["mac-checkout.sh", "mac-identity.sh", "main-route.cjs"],
                       ["main-mac-python.cjs", "main-mac-python.test.cjs"]):
            self.assertEqual(classify(common + [".github/routing/" + f for f in extras]),
                             {"ci", "docs", "mac_host"})
        self.assertEqual(classify([".github/routing/main-route.test.cjs"]), {"ci"})
        self.assertEqual(classify([".github/workflows/main-local-win.yml"]), {"ci", "windows", "rn"})
        self.assertEqual(classify([".github/routing/apple-adapter.sh"]), {"ci", "apple"})
        self.assertEqual(classify(common + ["sdk/android/a"]), {"ci", "docs", "mac_host", "android", "rn"})
        self.assertEqual(classify(common + ["unrecognized"]), {"ci", "docs", "mac_host", "web"})
        for path in (".github/workflows/main-regression.yml", ".github/routing/core.py",
                     ".github/routing/mac-new.sh", ".github/workflows/ci-sdk.yml"):
            self.assertTrue(CORE <= classify(common + [path]))

    def test_consumer_closure(self):
        self.assertEqual(classify(["demos/windows-cpp/main.cpp"]), {"windows"})
        self.assertEqual(classify([".github/routing/native-windows.cmd"]),
                         {"ci", "release", "windows", "rn", "rnw"})
        self.assertIn("rnw", classify(["tools/release/build_preview.py"]))
        self.assertEqual(classify([".github/routing/web-pr.sh"]),
                         {"ci", "release", "web", "web_server", "mcp"})
        self.assertEqual(classify(["sdk/react-native/windows/main.cpp"]), {"rn", "windows", "rnw"})
        self.assertEqual(classify(["sdk/react-native/src/controller.ts"]), {"rn"})
        self.assertEqual(classify(["demos/web/index.html", "docs/a"]), {"live", "web", "docs"})
        self.assertEqual(classify(["demos/web/serve.py"]), {"web", "web_server"})
        self.assertEqual(classify(["verification/sdk_js/test_server.py"]), {"web", "web_server"})
        self.assertEqual(classify(["tools/ci/classify.py"]), {"ci"})
        for path in ("runtime/scene/x.cpp", "schema/axiom/v1/x.proto", "CMakeLists.txt",
                     "deps.lock.json"):
            self.assertTrue({"mcp", "rn", "plugin", "protocol_package", "apple", "windows",
                             "web", "android", "core"} <= classify([path]), path)

    def test_main_script_rename_or_delete_keeps_previous_owner(self):
        old = b".github/routing/mac-tools.sh"
        for status, paths, extra in [(b"D\0" + old + b"\0", old + b"\0", set()),
                                     (b"R100\0" + old + b"\0docs/a\0", old + b"\0docs/a\0", {"docs"})]:
            with patch("tools.ci.classify.subprocess.check_output", side_effect=[b"base", status, paths]):
                self.assertEqual(classify(changed_paths("base", "head", 1)), {"mac_host", "ci"} | extra)

    def test_inconsistent_diff_falls_back(self):
        with patch("tools.ci.classify.subprocess.check_output",
                   side_effect=[b"base", b"D\0sdk/web/x\0", b"docs/x\0"]):
            with self.assertRaises(ValueError):
                changed_paths("base", "head", 1)

    def test_delete_preserves_owner(self):
        with patch("tools.ci.classify.subprocess.check_output",
                   side_effect=[b"base", b"D\0sdk/web/x\0", b"sdk/web/x\0"]):
            self.assertEqual(classify(changed_paths("base", "head", 1)), WEB)

    def test_simulator_scope(self):
        from tools.ci.classify import needs_simulator
        shared = ["runtime/semantic/value.cpp", "docs/guide.md"]
        self.assertFalse(needs_simulator(shared))
        self.assertTrue(needs_simulator([]))
        for path in ("runtime/platform/apple/a.cpp", "runtime/render/metal.cpp",
                     "runtime/semantic/CMakeLists.txt", "semantic-sdk.lock.json",
                     "tools/release/native_package.py", "unexpected"):
            self.assertTrue(needs_simulator(shared + [path]))

    def test_conservative_fallback(self):
        for paths in ([], ["new/unknown"], ["../x"], [""]):
            self.assertEqual(classify(paths), {"web"})
        self.assertEqual(classify(["docs/a", "new/unknown"]), {"docs", "web"})

    def test_gate_fails_closed(self):
        self.assertTrue(gate({"web"}, {"web": "success"}))
        for result in ("failure", "cancelled", "skipped", "", None):
            self.assertFalse(gate({"web"}, {"web": result}))
        self.assertFalse(gate(set(), {}))
        self.assertFalse(gate({"web", "windows"}, {"web": "success"}))
        self.assertFalse(gate({"unknown"}, {"unknown": "success"}))

    def test_rename_and_delete_include_old_names(self):
        with tempfile.TemporaryDirectory() as directory:
            def git(*args):
                return subprocess.check_output(["git", "-C", directory, *args]).decode().strip()
            git("init", "-q")
            git("config", "user.name", "Test")
            git("config", "user.email", "test@example.invalid")
            (Path(directory) / "docs").mkdir()
            (Path(directory) / "docs" / "old").write_text("content")
            git("add", ".")
            git("commit", "-qm", "base")
            base = git("rev-parse", "HEAD")
            (Path(directory) / "sdk" / "web").mkdir(parents=True)
            git("mv", "docs/old", "sdk/web/new")
            git("commit", "-qm", "rename")
            original = subprocess.check_output
            with patch("tools.ci.classify.subprocess.check_output", side_effect=lambda args: original(["git", "-C", directory, *args[1:]])):
                self.assertEqual(classify(changed_paths(base, "HEAD")), WEB | {"docs"})
                self.assertEqual(classify(changed_paths(base, "HEAD", 1)), WEB | {"docs"})
                with self.assertRaises(ValueError):
                    changed_paths(base, "HEAD", 2)


if __name__ == "__main__":
    unittest.main()
