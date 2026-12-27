"""Trusted selection, actual reverse consumers and conservative paths."""
from copy import deepcopy
from pathlib import Path

from tools.ci import impact, mac_consumers as suites, targets
from tools.ci.test_impact import Repository

ROOT = Path(__file__).resolve().parents[2]
RENDER = "runtime/render/src/frame_plan.cpp"
CLI = "tools/axiom-cli/main.cpp"
WEB = "sdk/web/pointer_input.mjs"
MANAGED = suites.MCP + "headless/managed-web/app.mjs"
GATEWAY = suites.MCP + "src/gateway.ts"


class Consumers(Repository):
    def setUp(self):
        super().setUp()
        for name in (RENDER, CLI, WEB, MANAGED, GATEWAY, suites.AGENT, suites.SERVICE,
                     suites.PROJECT, "runtime/render/CMakeLists.txt", "demos/web/serve.py"):
            self.write(name, (ROOT / name).read_text())
        self.start = self.commit()

    def edit(self, *paths, line="// local edit", **opts):
        for name in paths:
            self.write(name, (Path(name).read_text() if Path(name).is_file() else "") + "\n" + line + "\n")
        return self.plan(self.start, self.commit(), **opts)

    def test_pixels_keep_all_image_and_cross_runtime_comparisons(self):
        p = self.edit(RENDER)
        self.assertEqual(set(p["targets"]) & suites.ALL, suites.PIXELS)
        self.assertTrue({"webgl", "jni", "native-link", "apple-runtime"} <= set(p["targets"]))
        self.assertFalse({"cli-mac", "project-cli", "project-roundtrip"} & set(p["targets"]))
        self.assertIn("pixels", p["reasons"][0]["mac_consumers"]["reason"])
        self.assertEqual(sum(suites.SUITES[t][1] for t in suites.PIXELS - {suites.BROWSER}), 15)

    def test_sessions_project_and_cli_are_not_interchangeable(self):
        for path in (suites.AGENT, GATEWAY):
            p = self.edit(path)
            self.assertEqual(suites.ALL & set(p["targets"]), suites.SESSION)
            self.assertIn("managed-session", p["targets"])
            self.assertNotIn("project-cli", p["targets"])
            self.assertTrue({"mcp", "web", "headless"} <= set(p["selected"]))
            self.assertNotIn("project-roundtrip", p["targets"])
            self.start = p["head"]
        for path in (MANAGED, suites.SERVICE, suites.PROJECT):
            p = self.edit(path)
            self.assertTrue({"w6-native", "w6-write", "w6-recovery", "project-cli",
                             "managed-web", "project-node", "w5-browser"} <= set(p["targets"]))
            self.assertNotIn("project-roundtrip", p["targets"])
            self.start = p["head"]
        self.assertIn("cli-mac", p["targets"])

    def test_host_and_installed_server(self):
        p = self.edit(CLI)
        self.assertIn("cli-mac", p["targets"])
        self.assertFalse(set(p["targets"]) & suites.ALL)
        self.start = p["head"]
        p = self.edit("demos/web/serve.py")
        self.assertTrue({"headless", "web_server", "web"} <= set(p["selected"]))
        self.assertEqual(suites.ALL & set(p["targets"]), {"w5-controller", "w5-browser"})
        self.start = p["head"]
        p = self.edit(WEB)
        self.assertNotIn("headless", p["selected"])

    def test_mixed_union_and_unreviewed_changes(self):
        p = self.edit(suites.AGENT, MANAGED, RENDER)
        self.assertTrue(suites.ALL <= set(p["targets"]))
        self.assertEqual(p["targets"].count("project-cli"), 1)
        self.start = p["head"]
        for extra in ("sdk/native/include/axiom/native.h", "new-owner.bin", "tools/ci/mac_schedule.py",
                      "schema/axiom/v1/proto/x.proto", "packages/axiom-mcp/headless/owner.mjs"):
            p = self.edit(extra, suites.AGENT)
            self.assertTrue(suites.ALL <= set(p["targets"]), extra)
            self.start = p["head"]
        with self.assertRaisesRegex(ValueError, "incomplete diff"):
            self.edit(RENDER, suites.AGENT, count=1)

    def test_fallback_on_interface_and_rename_and_legacy(self):
        p = self.edit(MANAGED, line="export function change(){}")
        self.assertTrue(suites.ALL | {"project-roundtrip"} <= set(p["targets"]))
        self.start = p["head"]
        p = self.edit(suites.AGENT, mode="compare")
        self.assertTrue(suites.ALL <= set(p["targets"]))
        self.start = p["head"]
        Path(MANAGED).rename(Path(MANAGED).with_name("moved.mjs"))
        p = self.plan(self.start, self.commit())
        self.assertTrue(suites.ALL | {"project-roundtrip"} <= set(p["targets"]))

    def test_shared_interfaces_reach_both_installs_and_the_managed_handoff(self):
        for name in ("sdk/web/axiom.mjs", "sdk/native/include/axiom/native.h", "tools/ci/mac_schedule.py"):
            p = self.edit(name)
            self.assertTrue(suites.ALL | {"project-cli", "project-node", "project-roundtrip"} <= set(p["targets"]))
            self.start = p["head"]

    def test_mode_changes_and_missing_recovery_dependencies(self):
        path = Path(suites.AGENT)
        path.chmod(0o755)
        p = self.edit(RENDER, suites.AGENT)
        self.assertTrue(suites.ALL <= set(p["targets"]))
        with self.assertRaisesRegex(ValueError, "writer"):
            suites.validate(["w6-recovery", "w5-browser"], ["headless"])

    def test_pre_split_floor_and_missing_data(self):
        p = self.edit(RENDER)
        old = deepcopy(p)
        old["targets"] = [t for t in old["targets"] if t not in suites.ALL]
        widened = impact.apply_floor(deepcopy(p), old)
        self.assertTrue(suites.ALL <= set(widened["targets"]))
        for incomplete in (old["targets"], ["w5-browser"], ["w5-controller"]):
            with self.assertRaises(ValueError):
                targets.validate(incomplete, p["selected"])
