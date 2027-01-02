import json
from pathlib import Path
import unittest
from unittest.mock import patch

from tools.ci import classify, impact, pr_gate, targets


ROOT = Path(__file__).resolve().parents[2]


class PRNoMac(unittest.TestCase):
    def test_all_lane_combinations_never_dispatch_mac(self):
        lanes = sorted(classify.LANES)
        # Each lane is tested on its own and alongside all other lanes.
        for selected in ([lane] for lane in lanes):
            for source in (set(selected), set(selected) | set(lanes)):
                tasks = targets.combine(source, set())
                plan = {"selected": sorted(source), "targets": tasks}
                result = impact.pr_dispatch(plan)
                self.assertFalse(set(result["selected"]) & {"apple", "macos", "mac_host", "headless"})
                self.assertNotIn("mac", result["groups"])
                self.assertEqual((result["mac"], result["simulator"], result["apple_targets"]), ("none", False, []))
                self.assertTrue(source - {"apple", "macos", "mac_host", "headless"} <= set(result["selected"]))
                self.assertTrue(set(targets.subset("mac", tasks)).isdisjoint(result["targets"]))
                if source & {"apple", "macos", "mac_host"}:
                    self.assertIn("core", result["selected"])

    def test_render_driver_keeps_both_g5_executors_after_pr_projection(self):
        plan = impact.pr_dispatch({"selected": ["macos"], "targets": ["render-cache"],
                                   "reasons": [{"path": "runtime/render/tests/render_cache_test.cpp"}]})
        self.assertEqual(plan["targets"], ["g5-linux", "g5-windows"])
        self.assertEqual(plan["groups"], ["g5_windows", "target_linux"])
        self.assertEqual((plan["mac"], plan["apple_targets"], plan["simulator"]), ("none", [], False))

    def test_gate_rejects_legacy_mac_lanes(self):
        for lane in ("apple", "macos", "mac_host", "headless"):
            self.assertFalse(pr_gate.check([lane], {"classify": {"result": "success"}}))

    def test_trusted_non_mac_executor_and_version_exception(self):
        plan = {"selected": ["apple", "web"], "targets": ["webgl", "apple-build"],
                "execution": {"webgl": ["original", "web"], "apple-build": ["mac", "apple macos"]},
                "baseline": ["apple", "web"], "head": "head", "ancestor": "base", "base": "base", "merge": "merge",
                "reasons": [{"path": "sdk/version.json"}]}
        projected = impact.pr_dispatch(plan)
        self.assertEqual(projected["execution"]["webgl"], ["original", "web"])
        event = {"repository": {"full_name": "Mostorm-Labs/axiom"}, "pull_request": {
            "title": "Axiom SDK v1.2.3", "base": {"ref": "main"},
            "head": {"repo": {"full_name": "Mostorm-Labs/axiom"}, "ref": "release/v1.2.3"}}}
        with patch.object(impact, "git", side_effect=lambda _, ref: b'{"version":"1.2.2","buildNumber":0}' if ref.startswith("base:") else b'{"version":"1.2.3","buildNumber":0}'), \
                patch.object(impact.version_scope, "synchronized", return_value=True), \
                patch.object(impact.classify, "diff_paths", return_value=["sdk/version.json"]):
            result = impact.pr_dispatch(impact.version_pr_plan(plan, event))
            self.assertEqual(result["selected"], ["identity"])
            self.assertEqual(result["targets"], [])
            event["pull_request"]["title"] = "Prepare next SDK"
            event["pull_request"]["head"]["ref"] = "topic/version-sync"
            self.assertEqual(impact.version_pr_plan(plan, event)["selected"], ["identity"])
            event["pull_request"]["head"]["repo"]["full_name"] = "someone/fork"
            self.assertNotIn("version_pr", impact.version_pr_plan(plan, event))

    def test_pr_workflow_and_implicit_consumers(self):
        workflow = (ROOT / ".github/workflows/pr-gate.yml").read_text()
        self.assertNotIn("macos-15", workflow)
        self.assertNotIn("uses: ./.github/workflows/pr-mac.yml", workflow)
        self.assertNotIn("uses: ./.github/workflows/pr-apple-check.yml", workflow)
        self.assertIn("logical_apple_on_linux: true", workflow)
        self.assertIn("os: [windows-2025]", workflow)
        skia = (ROOT / ".github/workflows/r1-full-consumer-validation.yml").read_text()
        smoke = skia.split("  source-free-smoke:", 1)[1]
        pr_matrix = smoke.split("github.event_name == 'pull_request' && '", 1)[1].split("'", 1)[0]
        self.assertEqual({x["family"] for x in json.loads(pr_matrix)}, {"windows", "web", "android"})
        for name in ("pr-apple-controller", "pr-apple-local", "pr-apple-check", "pr-mac", "pr-capacity"):
            self.assertFalse((ROOT / f".github/workflows/{name}.yml").exists())

    def test_formal_and_existing_schedule_unchanged(self):
        regression = (ROOT / ".github/workflows/main-regression.yml").read_text()
        self.assertIn("uses: ./.github/workflows/pr-ios.yml", regression)
        self.assertIn("simulator: ${{ 'true' }}", regression)
        schedule = (ROOT / ".github/workflows/g0-conformance.yml").read_text()
        self.assertIn('cron: "17 2 * * *"', schedule)
        release = (ROOT / ".github/workflows/sdk-execute.yml").read_text()
        self.assertIn("uses: ./.github/workflows/main-regression.yml", release)


if __name__ == "__main__":
    unittest.main()
