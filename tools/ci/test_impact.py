"""Exercise the planner on data-only commits, without running any fixture."""
import os
import json
import sys
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import impact as api
from tools.ci.pr_gate import check


PLANNER = [
    "tools/ci/impact.py", "tools/ci/test_impact.py",
    "tools/ci/policy/history.tsv", "tools/ci/policy/mode", "tools/ci/policy/notices.txt",
]


class Repository(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(temp.name)
        self.git("init", "-q")
        self.git("config", "core.autocrlf", "false")
        self.git("config", "user.name", "fixture")
        self.git("config", "user.email", "fixture@example.invalid")
        self.merges = {}
        self.workflow = ".github/workflows/manual.yml"
        self.script = "tools/release/announce.py"
        self.shared = [api.TEST, api.FORMAL, api.SENDER, "tools/release/registry_receipt.py"]
        for p in self.shared + ["tools/ci/example", "docs/guide.md"]:
            self.write(p, "original")
        self.base = self.commit()
        self.write(self.workflow, "permissions: read-all\nrun: announce")
        self.write(self.script, "raise Exception('announce fixture must never execute')")
        self.write(api.TEST, "original\nimport announce")
        self.tip = self.commit()
        pair = [self.workflow, self.script]
        proof = api.fingerprint(self.base, self.shared) + ":" + api.fingerprint(self.tip, self.shared + pair)
        allow = Path(temp.name) / ".git"
        (allow / "notices.txt").write_text(proof + "\n")
        # Keep policy identity inputs outside the synthetic Git tree.
        (allow.parent / "version_scope.py").write_bytes((api.POLICY.parent / "version_scope.py").read_bytes())
        policy = patch.object(api, "POLICY", allow)
        policy.start()
        self.addCleanup(policy.stop)

    def git(self, *args):
        return subprocess.check_output(["git", *args], text=True).strip()

    def write(self, path, contents):
        Path(path).parent.mkdir(exist_ok=True, parents=True)
        Path(path).write_text(contents)

    def commit(self):
        self.git("add", "-A", "--", ".", ":(exclude)version_scope.py")
        self.git("commit", "-qm", "fixture")
        return self.git("rev-parse", "HEAD")

    def plan(self, base=None, tip=None, **options):
        base, tip = base or self.base, tip or self.tip
        # Both planners see the same merge object even across a clock tick.
        if (base, tip) not in self.merges:
            self.merges[base, tip] = self.git("commit-tree", tip + "^{tree}", "-p", base, "-p", tip, "-m", "merge")
        # Freeze the historical obligations independently of the dispatch projection.
        actual = options.pop("current", False)
        current = api.compare(base, tip, self.merges[base, tip], **options)
        self.assertFalse({"rn", "rnw", "windows_remote"} & set(current["selected"]))
        self.assertFalse(any(t.startswith(("rn-", "rnw-")) for t in current["targets"]))
        if actual:
            return current
        previous = api._historical(base, tip, self.merges[base, tip], **options)
        if not any(api.local_demo(item["path"]) for item in previous["reasons"]):
            self.assertTrue(set(previous["selected"]) - {"rn", "rnw", "windows_remote"} <= set(current["selected"]))
            mapped = {"native-link": "windows-link", "commands": "command-contract"}
            for task in previous["targets"]:
                if not task.startswith(("rn-", "rnw-")):
                    self.assertIn(mapped.get(task, task), current["targets"])
        return previous


class ImpactTests(Repository):
    def test_incomplete_count_keeps_known_routes_and_adds_web(self):
        self.write("docs/guide.md", "updated")
        tip = self.commit()
        plan = self.plan(self.tip, tip, count=2, current=True)
        self.assertEqual(set(plan["selected"]), {"docs", "web"})

    def test_unknown_path_preserves_known_routes(self):
        self.write("mystery/thing.xyz", "new")
        self.write("docs/guide.md", "updated")
        tip = self.commit()
        plan = self.plan(self.tip, tip, current=True)
        self.assertEqual(set(plan["selected"]), {"docs", "web"})

    def test_version_pr_projection_uses_web_and_rejects_other_metadata(self):
        event = {"repository": {"full_name": "Mostorm-Labs/axiom"},
                 "pull_request": {"title": "Axiom SDK v3.4.5", "draft": False,
                                  "base": {"ref": "main"},
                                  "head": {"ref": "release/v3.4.5", "repo": {"full_name": "Mostorm-Labs/axiom"}}}}
        self.write("sdk/version.json", '{"version":"3.4.4", "buildNumber":0}')
        base = self.commit()
        self.write("sdk/android/file.cpp", "platform")
        self.write("sdk/version.json", '{"version":"3.4.5", "buildNumber":0}')
        report = self.plan(base, self.commit(), current=True)
        self.assertNotEqual(api.version_pr_plan(report, event)["selected"], ["web"])
        with patch.object(api.version_scope, "synchronized", return_value=True):
            self.assertEqual(api.version_pr_plan(report, event)["selected"], ["web"])
        event["pull_request"]["head"]["ref"] = "feature/next-sdk"
        event["pull_request"]["title"] = "Prepare next SDK"
        with patch.object(api.version_scope, "synchronized", return_value=True):
            self.assertEqual(api.version_pr_plan(report, event)["selected"], ["web"])
            event["pull_request"]["head"]["repo"]["full_name"] = "other/fork"
            self.assertNotEqual(api.version_pr_plan(report, event)["selected"], ["web"])

    def test_rotation_runs_apple_host_in_floor_and_candidate(self):
        paths = [api.classify.SDK_RELEASE, ".github/workflows/sdk-execute.yml",
                 "tools/release/tests/release-entry.test.cjs"]
        for path in paths:
            self.write(path, "old")
        base = self.commit()
        for path in paths:
            self.write(path, "renewed")
        head = self.commit()
        floor = self.plan(base, head, current=True, mode="legacy")
        plan = self.plan(base, head, current=True)
        api.apply_floor(plan, floor)
        for report in (floor, plan):
            self.assertEqual(api.targets.bundle_roles(report), [
                "adapter", "apple-build", "apple-host", "ios-arm64",
                "ios-simulator-arm64", "macos-arm64", "metal"])
        self.write("docs/guide.md", "unrelated")
        mixed = self.plan(base, self.commit(), current=True)
        self.assertNotIn("apple-host", mixed["targets"])

    def test_reviewed_add_delete_and_shadow(self):
        self.assertEqual(self.plan()["selected"], ["ci", "release"])
        shadow = self.plan(mode="compare")
        self.assertEqual(shadow["selected"], shadow["baseline"])
        self.assertEqual(shadow["candidate"], ["ci", "release"])
        for path in (self.workflow, self.script):
            Path(path).unlink()
        self.write(api.TEST, "original")
        self.assertEqual(self.plan(self.tip, self.commit())["selected"], ["ci", "release"])

    def test_write_permission_or_extra_caller_rejected(self):
        self.write(".github/routing/other.py", "import announce")
        self.assertIsNone(self.plan(tip=self.commit())["notice"])
        Path(".github/routing/other.py").unlink()
        self.write(self.workflow, "permissions: write-all")
        self.assertIsNone(self.plan(tip=self.commit())["notice"])

    def test_script_and_test_tampering(self):
        self.write(self.script, "pass")
        self.assertIsNone(self.plan(tip=self.commit())["notice"])
        Path(api.TEST).unlink()
        self.assertIsNone(self.plan(tip=self.commit())["notice"])

    def test_mixed_union_policy_and_unknown(self):
        self.write("sdk/react-native/windows/AxiomModule.h", "binding")
        result = self.plan(tip=self.commit())
        self.assertEqual(set(result["selected"]), {"rn", "rnw", "windows", "ci", "release"})
        self.write("tools/ci/classify.py", "pass")
        result = self.plan(tip=self.commit())
        self.assertTrue(set(result["baseline"]) <= set(result["selected"]))
        self.write("mystery/run.py", "pass")
        self.assertTrue({"ci", "release", "web", "windows"} <= set(self.plan(tip=self.commit())["selected"]))

    def test_truncation_and_stale_merge(self):
        self.assertIn("web", self.plan(count=2)["selected"])
        with self.assertRaises(ValueError):
            api.compare(self.base, self.tip, self.tip)

    def test_document_and_move(self):
        self.write("docs/guide.md", "edited")
        tip = self.commit()
        self.assertEqual(self.plan(self.tip, tip)["selected"], ["docs"])
        Path("docs/guide.md").rename("docs/runner.py")
        moved = self.plan(tip, self.commit(), count=1)
        self.assertEqual(len(moved["reasons"]), 2)
        self.assertTrue(api.classify.CORE <= set(moved["selected"]))
        self.write("docs/api/canvas_runtime_api_v1.manifest.json", "{}")
        self.assertIn("ci", self.plan(tip, self.commit())["selected"])

    def test_fc08_and_linux_server(self):
        self.write("tests/fc08/fixtures/input-overlay.json", "{}")
        self.assertIn("ci", self.plan(self.tip, self.commit())["selected"])
        self.write("demos/web/serve.py", "pass")
        self.assertIn("web_server", self.plan(self.tip, self.commit())["selected"])

    def test_rollback_keeps_mandatory_checks(self):
        self.write("demos/web/serve.py", "pass")
        changed = self.commit()
        old = self.plan(tip=changed, mode="legacy")
        self.assertTrue({"web", "windows", "web_server"} <= set(old["selected"]))
        with self.assertRaises(ValueError):
            self.plan(mode="invalid")

    def test_shared_release_edit_blocks_notice(self):
        self.write(api.FORMAL, "permissions: write-all")
        result = self.plan(tip=self.commit())
        self.assertIsNone(result["notice"])
        self.assertEqual(result["selected"], result["baseline"])

    def test_linux_only_edits_need_replay_on_both_sides_of_the_diff(self):
        start = self.tip
        for path in PLANNER:
            for change in ("add", "modify", "delete"):
                with self.subTest(path=path, change=change):
                    if change == "delete":
                        Path(path).unlink()
                    else:
                        self.write(path, change)
                    end = self.commit()
                    result = self.plan(start, end, count=1)
                    self.assertEqual(result["replay_inputs"], [path])
                    self.assertEqual(result["candidate"], ["ci"])
                    self.assertEqual(result["selected"], ["ci"])
                    self.assertEqual(result["mac"], "none")
                    self.assertIn("Linux PR planning", result["reasons"][0]["rule"])
                    start = end

    def test_linux_dispatch_requires_ci_without_historical_replay(self):
        gate = (Path(__file__).resolve().parents[2] / ".github/workflows/pr-gate.yml").read_text()
        classify = gate.split("\n  classify:\n", 1)[1].split("\n  docs:\n", 1)[0]
        ci = gate.split("\n  ci:\n", 1)[1].split("\n  release:\n", 1)[0]
        for step in ("--floor", "selection below trusted base"):
            self.assertIn(step, classify)
        self.assertNotIn("--replay", gate)
        self.assertNotIn("--trusted-history", gate)
        self.assertNotIn("manual_replay_tests", gate)
        for step in ("ubuntu-24.04", "actionlint", "tools.ci.test_impact", "tools.ci.test_classify",
                     "tools.ci.test_scope", "tools.ci.test_pr_gate", "tools/check_docs.py",
                     "tools/check_runtime_abi_manifest.py", "tools/fc08/check_runtime_inputs.py"):
            self.assertIn(step, ci)
        jobs = {"classify": {"result": "success"}}
        self.assertFalse(check(["ci"], jobs))
        for status in ("failure", "skipped", "cancelled", "success"):
            jobs["ci"] = {"result": status}
            self.assertEqual(check(["ci"], jobs), status == "success")

    def test_ci_classification_does_not_read_or_replay_historical_corpus(self):
        self.write(PLANNER[0], "changed planner")
        end = self.commit()
        with patch.object(api, "history", side_effect=AssertionError("history read")), \
             patch.object(api, "replay", side_effect=AssertionError("history replay")):
            self.assertIn("ci", self.plan(self.tip, end, current=True)["selected"])

    def test_historical_replay_is_a_manual_read_only_workflow(self):
        root = Path(__file__).resolve().parents[2]
        workflow = (root / ".github/workflows/ci-boundary-contract.yml").read_text()
        trigger = workflow.split("\non:\n", 1)[1].split("\npermissions:\n", 1)[0]
        self.assertIn("workflow_dispatch:", trigger)
        for event in ("pull_request", "schedule", "push", "workflow_call"):
            self.assertNotIn(event + ":", trigger)
        for required in ("contents: read", "ubuntu-24.04", "ref: main", "fetch-depth: 0",
                         "--replay", "--trusted-history", "tools/ci/policy/history.tsv",
                         "tools.ci.manual_replay_tests"):
            self.assertIn(required, workflow)
        self.assertIn("options: [static, replay]", trigger)
        self.assertIn("default: static", trigger)
        static, replay = workflow.split("\n  replay:\n")
        self.assertIn("if: inputs.mode == 'static'", static)
        self.assertIn("if: inputs.mode == 'replay'", replay)
        self.assertNotIn("--replay", static)
        self.assertNotIn("test_ci_trigger_boundaries", replay)
        self.assertNotIn("continue-on-error", workflow)
        self.assertNotIn("self-hosted", workflow)

    def test_trusted_bootstrap_and_next_policy_edit(self):
        for path in PLANNER:
            self.write(path, "policy")
        self.write("docs/guide.md", "guide")
        end = self.commit()
        # Simulate a base classifier predating these newly registered files.
        with patch.object(api.classify, "CI_ONLY", api.classify.CI_ONLY.difference(PLANNER)):
            old = api.classify.plan(self.tip, end, 6)
        result = api.apply_floor(self.plan(self.tip, end), old)
        self.assertEqual(result["candidate"], ["ci", "docs"])
        self.assertEqual(result["selected"], old["selected"])
        self.assertEqual(set(result["floor_kept"]), api.classify.CORE | {"infrastructure"})
        self.assertEqual(result["mac"], "headless")
        self.assertEqual(result["replay_inputs"], sorted(PLANNER))
        # With the reviewed planner in the base, no platform is requested.
        for path in PLANNER:
            self.write(path, "updated")
        next_head = self.commit()
        trusted = self.plan(end, next_head, mode="legacy")
        next_plan = api.apply_floor(self.plan(end, next_head), trusted)
        for field in ("baseline", "trusted", "candidate", "selected"):
            self.assertEqual(next_plan[field], ["ci"])
        self.assertEqual(next_plan["floor_kept"], [])
        self.assertEqual(next_plan["mac"], "none")

    def test_policy_cannot_drop_required_checks_or_reuse_stale_selection(self):
        self.write(PLANNER[0], "policy")
        self.write("sdk/native/src/metal_surface.mm", "surface")
        end = self.commit()
        trusted = self.plan(self.tip, end, mode="legacy")
        candidate = self.plan(self.tip, end)
        self.assertEqual(set(candidate["candidate"]), {"ci", "apple", "macos", "android", "rn", "rnw", "windows"})
        candidate.update(candidate=["docs"], selected=["docs"], simulator=False, mac="none")
        result = api.apply_floor(candidate, trusted)
        self.assertEqual(set(result["selected"]), set(trusted["selected"]) | {"docs"})
        self.assertTrue(result["simulator"])
        self.assertEqual(result["mac"], "hosted")
        for invalid in (dict(head="stale"), dict(merge="stale"), dict(reasons=[]),
                        dict(selected=[]), dict(selected=["bogus"])):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                api.apply_floor(candidate, trusted | invalid)

    def test_planner_move_and_mixed_consumer(self):
        self.write(PLANNER[1], "test")
        start = self.commit()
        dest = Path("sdk/react-native/windows/AxiomModule.h")
        dest.parent.mkdir(parents=True)
        source = Path(PLANNER[1])
        for old, new in ((source, dest), (dest, source)):
            old.rename(new)
            end = self.commit()
            moved = self.plan(start, end, count=1)
            self.assertEqual(set(moved["selected"]), {"ci", "rn", "rnw", "windows"})
            self.assertEqual(moved["replay_inputs"], [PLANNER[1]])
            self.assertEqual(moved["mac"], "none")
            start = end

    def test_all_planner_files_keep_real_consumers(self):
        for path in PLANNER:
            self.write(path, "policy")
        for path, expected in (
            ("sdk/react-native/windows/AxiomModule.h", {"ci", "rn", "rnw", "windows"}),
            ("sdk/native/src/metal_surface.mm", {"ci", "rn", "rnw", "windows", "apple", "macos", "android"}),
            ("tools/ci/policy/unknown.py", api.classify.CORE | {"ci", "infrastructure"}),
            ("unregistered/new.py", {"ci", "web"}),
        ):
            with self.subTest(path=path):
                self.write(path, "consumer")
                end = self.commit()
                result = api.apply_floor(self.plan(self.tip, end), self.plan(self.tip, end, mode="legacy"))
                self.assertEqual(result["replay_inputs"], sorted(PLANNER))
                self.assertEqual(set(result["candidate"]), expected)
                self.assertEqual(set(result["selected"]), expected)
                Path(path).unlink()

    def test_executable_planning_input_is_not_linux_only(self):
        self.write(PLANNER[0], "policy")
        start = self.commit()
        self.git("update-index", "--chmod=+x", PLANNER[0])
        self.git("commit", "-qm", "mode change")
        result = self.plan(start, "HEAD")
        self.assertEqual(set(result["selected"]), api.classify.LANES)

    def test_gate_write_permission_is_not_a_planner_only_change(self):
        self.write(PLANNER[0], "policy")
        self.write(".github/workflows/pr-gate.yml", "permissions:\n  actions: write\n")
        result = self.plan(self.tip, self.commit())
        self.assertEqual(set(result["selected"]), api.classify.LANES)
