"""PR-only graph, dispatch and receipt contracts. Git fixtures are never executed."""
import copy
import io
import json
from pathlib import Path
import subprocess
from types import SimpleNamespace
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import android_preview, apple_targets, classify, impact, target_checks as checks, targets
from tools.ci.test_impact import Repository

ROOT = Path(__file__).resolve().parents[2]
WEB = "runtime/render/src/webgl_surface_backend.cpp"
METAL = "sdk/native/src/metal_surface.mm"
ANDROID = "sdk/native/src/android_surface.cpp"
RNW = "sdk/react-native/windows/AxiomModule.h"
PROJECT = "sdk/native/node/project-bundle.mjs"
SPEC = "sdk/react-native/src/specs/NativeAxiom.ts"


class AndroidPreviewArtifact(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        executable = self.root / "test-executable"
        executable.write_bytes(b"preview binary")
        self.stage = self.root / "stage"
        self.identity = {"run": "123", "attempt": 1, "merge": "a" * 40, "tree": "b" * 40}
        android_preview.record(executable, self.stage, self.identity)

    def test_rejects_wrong_attempt_corrupt_binary_and_extra_files(self):
        with self.assertRaises(ValueError):
            android_preview.verify(self.stage, dict(self.identity, attempt=2))
        binary = self.stage / "axiom_android_preview_tests"
        binary.write_bytes(b"tampered")
        with self.assertRaises(ValueError):
            android_preview.verify(self.stage, self.identity)
        binary.write_bytes(b"preview binary")
        (self.stage / "extra").write_text("unexpected")
        with self.assertRaises(ValueError):
            android_preview.verify(self.stage, self.identity)

    def test_execution_requires_success_marker_and_cleans_up_on_failure(self):
        calls = []
        def runner(args, **kwargs):
            calls.append(args)
            return SimpleNamespace(stdout="AXIOM_ANDROID_PREVIEW_OK\n")
        android_preview.execute(self.stage, self.identity, runner)
        self.assertEqual(calls[-1][1:4], ["shell", "rm", "-f"])
        def missing_marker(args, **kwargs):
            calls.append(args)
            return SimpleNamespace(stdout="")
        with self.assertRaises(ValueError):
            android_preview.execute(self.stage, self.identity, missing_marker)
        self.assertEqual(calls[-1][1:4], ["shell", "rm", "-f"])
        def failed_test(args, **kwargs):
            calls.append(args)
            if len(args) == 3 and args[1] == "shell":
                raise subprocess.CalledProcessError(1, args)
            return SimpleNamespace(stdout="")
        with self.assertRaises(subprocess.CalledProcessError):
            android_preview.execute(self.stage, self.identity, failed_test)
        self.assertEqual(calls[-1][1:4], ["shell", "rm", "-f"])


class ChangelistRouting(Repository):
    def test_real_sync_plus_only_the_target_note(self):
        from tools.ci import changelist, version_scope as version
        sources = {p:(ROOT / p).read_text() for p in version.CANDIDATES}
        for path, value in sources.items():
            self.write(path, value)
        self.write("tools/ci/changelist.py", "policy present")
        base = self.commit()
        old = json.loads(sources[version.VERSION])["version"]
        prefix, patch_number = old.rsplit(".", 1)
        target = prefix + "." + str(int(patch_number)+1)
        mcp = json.loads(sources[version.MCP + "package.json"])["version"]
        for path, value in sources.items():
            self.write(path, version.render(path, value, (old, target), (mcp, mcp)))
        repo = {"full_name":"Mostorm-Labs/axiom"}
        event = {"repository":repo, "pull_request":{"base":{"ref":"main"}, "head":{"repo":repo}}}
        def route():
            tip = self.commit()
            report = self.plan(base, tip, current=True)
            return impact.version_pr_plan(report, event)

        self.assertNotIn("version_pr", route())
        name = changelist.path(target)
        text = changelist.Notes("full", target, old, base, base, "**新增**\n- Web 支持缩放。").encode().decode()
        self.write(name, text)
        exact = route()
        self.assertTrue(exact["version_pr"])
        self.assertEqual(exact["selected"], ["identity"])
        self.assertEqual(exact["targets"], [])
        self.write(name, text.replace("缩放", "其他功能"))
        drift = self.commit()
        self.assertIs(impact.version_pr_plan(plan := dict(exact, merge=drift, version_pr=False), event), plan)
        self.write(name, "invalid")
        self.assertNotIn("version_pr", route())
        self.write(name, text)
        self.write(changelist.path(old), text)
        self.assertNotIn("version_pr", route())
        Path(changelist.path(old)).unlink()
        self.write("sdk/web/feature.mjs", "export const feature = true")
        mixed = route()
        self.assertNotIn("version_pr", mixed)
        self.assertIn("web", mixed["selected"])
        Path("sdk/web/feature.mjs").unlink()
        lock = "demos/react-native/hosts/android/package-lock.json"
        synced = Path(lock).read_text()
        self.write(lock, sources[lock])
        self.assertNotIn("version_pr", route())
        self.write(lock, synced.replace('"integrity": "', '"integrity": "other', 1))
        self.assertNotIn("version_pr", route())


class Selection(Repository):
    def setUp(self):
        super().setUp()
        for path, (_, anchor, _) in targets.PRIVATE.items():
            self.write(path, "// old implementation\n")
            Path(anchor).parent.mkdir(parents=True, exist_ok=True)
            Path(anchor).write_bytes((ROOT / anchor).read_bytes())
        self.start = self.commit()

    def edit(self, *paths, change="// ordinary edit\n", **kwargs):
        for path in paths:
            self.write(path, change)
        return self.plan(self.start, self.commit(), **kwargs)

    def version_sync(self):
        from tools.ci.test_scope import ScopeTests
        from tools.ci import version_scope as version

        old, sdk, mcp = ScopeTests().version_fixture()
        paths = version.SDK | version.HOSTS.keys() | {version.PLAN}
        mixed = [SPEC, "sdk/native/include/axiom/native.h", "tools/release/native_package.py",
                 "sdk/react-native/apple/AxiomNative.mm", "unmapped-input"]
        for p in paths | {version.MCP + "package.json"}:
            self.write(p, old[p])
        for p in mixed:
            self.write(p, "original")
        base = self.commit()
        for p in paths:
            self.write(p, version.render(p, old[p], sdk, (mcp[0], mcp[0])))
        return base, self.commit(), mixed, sdk[1]

    def test_version_pr_projects_only_proven_sync_to_static_identity(self):
        base, tip, _, _ = self.version_sync()
        normal = self.plan(base, tip, current=True)
        # Without a trusted PR event keep the ordinary consumer floor.
        self.assertEqual(normal["selected"], ["web"])
        repo = {"full_name": "Mostorm-Labs/axiom"}
        event = {"repository": repo, "pull_request": {
            "base": {"ref": "main"}, "head": {"ref": "topic/next", "repo": repo},
            "title": "Prepare next SDK"}}
        for action in ("opened", "synchronize", "ready_for_review", "reopened", "edited"):
            with self.subTest(action=action):
                plan = impact.pr_dispatch(impact.version_pr_plan(normal, event | {"action": action}))
                self.assertTrue(plan["version_pr"])
                self.assertEqual(plan["selected"], ["identity"])
                for key in ("targets", "groups", "apple_targets"):
                    self.assertEqual(plan[key], [])
                self.assertFalse(plan["execution"] or plan["simulator"])
        for key, value in (("base", {"ref": "other"}), ("head", {"repo": {"full_name": "a/fork"}})):
            changed = event | {"pull_request": event["pull_request"] | {key: value}}
            self.assertIs(impact.version_pr_plan(normal, changed), normal)
        incomplete = self.plan(base, tip, count=1, current=True)
        self.assertIs(impact.version_pr_plan(incomplete, event), incomplete)
        # Neither an unlisted merge edit nor a dependency edit in a known
        # version file can be discounted by the static exception.
        lock = Path("demos/react-native/hosts/ios/package-lock.json")
        lock.write_text(lock.read_text().replace('"integrity": "', '"integrity": "changed', 1))
        changed = self.commit()
        forged = normal | {"merge": changed}
        self.assertIs(impact.version_pr_plan(forged, event), forged)
        mixed = self.plan(base, changed, current=True)
        self.assertIs(impact.version_pr_plan(mixed, event), mixed)
        self.write("sdk/native/include/axiom/native.h", "implementation")
        extra = normal | {"merge": self.commit()}
        self.assertIs(impact.version_pr_plan(extra, event), extra)

    def test_patch_sync_excludes_demo_hosts(self):
        base, tip, _, _ = self.version_sync()
        plan = self.plan(base, tip, current=True)
        self.assertFalse({"rn", "rnw", "windows_remote"} & set(plan["selected"]))
        self.assertFalse(any(t.startswith(("rn-", "rnw-")) for t in plan["targets"]))

    def missing_plan_field(self):
        from tools.ci import version_scope as version
        base, _, mixed, patch_version = self.version_sync()
        self.write(version.PLAN, json.dumps({"unsignedWindows": patch_version}, indent=2) + "\n")
        return base, self.commit(), mixed

    def test_missing_plan_field_rejects_exact_sync(self):
        base, tip, _ = self.missing_plan_field()
        removed = self.plan(base, tip, current=True)
        self.assertNotIn("rn-apple", removed["targets"])
        self.assertTrue({"release", "web", "windows"} <= set(removed["selected"]))
        self.assertFalse(any(r["rule"] == "reproduced patch metadata" for r in removed["reasons"]))

    def test_only_a_trusted_legacy_floor_can_require_demo_hosts(self):
        base, tip, _ = self.missing_plan_field()
        removed = self.plan(base, tip, current=True)
        self.assertNotIn("rn-apple", removed["targets"])
        floor = self.plan(base, tip, mode="legacy")
        self.assertIn("rn-apple", floor["targets"])
        impact.apply_floor(removed, floor)
        self.assertIn("rn-apple", removed["targets"])

    def test_mixed_patch_sync_keeps_native_checks_without_demo_hosts(self):
        base, _, mixed = self.missing_plan_field()
        for p in mixed:
            with self.subTest(path=p):
                self.write(p, "changed")
                plan = self.plan(base, self.commit(), current=True)
                self.assertFalse({"rn", "rnw"} & set(plan["selected"]))
                self.assertFalse(any(t.startswith(("rn-", "rnw-")) for t in plan["targets"]))
                self.assertIn("windows-link", plan["targets"])
                self.write(p, "original")

    def test_demo_only_and_mixed_dispatch(self):
        for path in (RNW, SPEC, "demos/react-native/hosts/android/package-lock.json",
                     "sdk/react-native/apple/Local.mm"):
            self.start = self.git("rev-parse", "HEAD")
            plan = self.edit(path, current=True, change=path)
            self.assertEqual(plan["selected"], ["ci"])
            self.assertEqual(plan["targets"], [])
        self.start = self.git("rev-parse", "HEAD")
        plan = self.edit(SPEC, "sdk/native/include/axiom/native.h", current=True)
        self.assertTrue({"windows-link", "jni", "native-abi"} <= set(plan["targets"]))

    def test_individual_private_targets(self):
        cases = {
            WEB: ("web", "webgl"),
            METAL: ("apple macos", "apple-build metal"),
            ANDROID: ("android rn", "jni"),
            RNW: ("rn rnw", "rnw-link"),
            PROJECT: ("headless mcp web", "cli-posix project-cli project-node project-roundtrip"),
            "runtime/control/src/canvas_control_service.cpp": ("web", "control"),
            "runtime/interaction/src/selection_session.cpp": ("web", "selection"),
            "runtime/input/src/input_router.cpp": ("web", "input"),
            "runtime/render/tests/ink_v2_work_test.cpp": ("macos", "ink-work"),
        }
        for task, stems in targets.INTERACTION.items():
            for stem in stems:
                cases[f"runtime/interaction/src/{stem}.cpp"] = ("ci web", task)
                cases[f"runtime/interaction/tests/{stem}_test.cpp"] = ("ci", task)
        # Apple paths require real host definitions and per-slice assertions.
        from tools.ci.test_apple_targets import CASES
        self.assertEqual(set(cases) | set(CASES), set(targets.PRIVATE))
        for path, (lanes, tasks) in cases.items():
            with self.subTest(path=path):
                # Each fixture starts at its immediate parent, even if the
                # previous assertion failed. Still require exactly one edit.
                self.start = self.git("rev-parse", "HEAD")
                plan = self.edit(path, count=1)
                self.assertEqual(plan["selected"], lanes.split())
                expected = tasks.split()
                if path == PROJECT:
                    expected = targets.expand_tasks(set(expected) | targets.mac_consumers.ALL)
                self.assertEqual(plan["targets"], expected)
                self.assertEqual(plan["reasons"][0]["target_rule"]["decision"],
                                 "verified private implementation")

    def test_android_preview_inputs_require_android_emulator(self):
        for path in (ANDROID, 'sdk/native/src/android_surface.hpp', 'CMakeLists.txt',
                     'sdk/native/CMakeLists.txt', 'sdk/native/tests/android_preview_test.cpp'):
            with self.subTest(path=path):
                self.start = self.git('rev-parse', 'HEAD')
                plan = self.edit(path, count=1, current=True)
                self.assertIn('android', plan['selected'])
                self.assertIn('jni', plan['targets'])
        self.start = self.git('rev-parse', 'HEAD')
        unrelated = self.edit('docs/guide.md', count=1, current=True)
        self.assertNotIn('jni', unrelated['targets'])
        self.assertNotIn('android', unrelated['selected'])

    def test_two_platforms_and_shared_producers(self):
        plan = self.edit(METAL, RNW)
        self.assertEqual(plan["selected"], ["apple", "macos", "rn", "rnw"])
        self.assertEqual(plan["targets"], ["apple-build", "metal", "rnw-link"])
        self.assertEqual(plan["mac"], "hosted")
        self.assertTrue(plan["simulator"])
        plan = self.edit(WEB, PROJECT, "tools/axiom-cli/main.cpp", "demos/web/serve.py")
        self.assertEqual(plan["mac"], "headless")
        self.assertEqual(plan["targets"].count("cli-mac"), 1)
        self.assertEqual(plan["selected"].count("web"), 1)
        self.assertIn("web_server", plan["selected"])
        self.assertEqual(plan["groups"].count("mac"), 1)
        self.assertNotIn("android", plan["selected"])

    def test_mac_scheduler_preserves_both_render_routes(self):
        ink = "runtime/render/tests/ink_v2_work_test.cpp"
        pair = self.edit(WEB, ink)
        self.assertEqual(pair["selected"], ["macos", "web"])
        self.assertEqual(pair["targets"], ["ink-work", "webgl"])
        self.start = pair["head"]
        policy = self.edit("tools/ci/mac_schedule.py", count=1)
        self.assertTrue({"webgl", "ink-work", "materials"} | targets.mac_consumers.ALL
                        <= set(policy["targets"]))
        self.assertEqual(policy["mac"], "headless")

    def test_notification_and_rnw_and_graphics(self):
        for path in (self.workflow, self.script):
            Path(path).unlink()
        self.write(impact.TEST, "original")
        plan = self.edit(RNW)
        self.assertEqual(plan["selected"], ["ci", "release", "rn", "rnw"])
        self.assertNotIn("windows", plan["selected"])
        plan = self.edit(RNW, change="draw(surface);")
        self.assertIn("windows", plan["selected"])
        self.assertIn("rnw-link", plan["targets"])

    def test_add_delete_move_type_and_preprocessor(self):
        Path(WEB).unlink()
        plan = self.plan(self.start, self.commit())
        self.assertTrue(classify.CORE <= set(plan["selected"]))
        self.start = plan["head"]
        plan = self.edit(WEB)
        self.assertTrue(classify.CORE <= set(plan["selected"]))
        self.start = plan["head"]
        Path(WEB).rename("sdk/native/src/windows_surface.cpp")
        plan = self.plan(self.start, self.commit(), count=1)
        self.assertTrue({"webgl", "rnw-link"} <= set(plan["targets"]))
        self.assertTrue(classify.CORE <= set(plan["selected"]))
        self.start = plan["head"]
        Path(METAL).chmod(0o755)
        plan = self.plan(self.start, self.commit())
        self.assertIn("android", plan["selected"])
        self.start = plan["head"]
        plan = self.edit(ANDROID, change="#ifdef __APPLE__")
        self.assertIn("apple", plan["selected"])

    def test_build_drift_policy_and_unknown_never_grant_reductions(self):
        self.write("runtime/render/CMakeLists.txt", "# change\n" + Path("runtime/render/CMakeLists.txt").read_text())
        self.start = self.commit()
        for path in (WEB, "runtime/render/tests/ink_v2_work_test.cpp"):
            plan = self.edit(path, count=1)
            self.assertTrue(classify.CORE <= set(plan["selected"]))
            self.assertEqual(plan["reasons"][0]["target_rule"]["decision"],
                             "consumer or build declaration changed")
            self.start = plan["head"]
        plan = self.edit(ANDROID, "tools/ci/policy/targets.json")
        self.assertIn("ci", plan["selected"])
        self.assertIn("windows", plan["selected"])
        self.assertIn("jni", plan["targets"])
        plan = self.edit("new-unknown-root/input.xyz")
        self.assertIn("web", plan["selected"])
        self.assertIn("new-unknown-root/input.xyz", plan["unknown"])

    def test_android_build_drift_preserves_conservative_fallback(self):
        path = "sdk/native/CMakeLists.txt"
        self.write(path, "# unexpected declaration\n" + Path(path).read_text())
        self.start = self.commit()
        plan = self.edit(ANDROID, count=1)
        self.assertTrue({"android", "apple", "macos", "windows"} <= set(plan["selected"]))
        self.assertIn("jni", plan["targets"])
        self.assertEqual(plan["reasons"][0]["target_rule"]["decision"],
                         "consumer or build declaration changed")

    def test_module_rollbacks_preserve_obligations(self):
        modes = targets.configuration()
        plan = self.edit(WEB, RNW)
        for mode in ("legacy", "compare"):
            with patch.object(targets, "configuration", return_value=dict(modes, webgl=mode)):
                report = self.plan(self.start, plan["head"])
                self.assertEqual(set(report["selected"]), classify.CORE)
                self.assertEqual(report["targets"], sorted({"rnw-link", "webgl"} | targets.mac_consumers.ALL))
                self.assertEqual("android" in report["candidate"], mode == "legacy")
        report = self.plan(self.start, plan["head"], mode="compare")
        self.assertEqual(report["candidate"], plan["candidate"])
        self.assertEqual(report["selected"], plan["baseline"])
        for mode in ("compare", "legacy"):
            report = self.plan(self.start, self.edit(SPEC, change=mode)["head"], mode=mode)
            self.assertTrue({"rnw-link", "rn-apple", "rn-android", "jni"} <= set(report["targets"]))

    def test_portable_race_without_native_and_mixed_merge(self):
        path = "packages/axiom-mcp/test/managed-web-races.test.mjs"
        first = self.edit(path, current=True)
        self.assertEqual(first["mac"], "none")
        self.assertIn("web-races", first["targets"])
        mixed = self.edit(METAL, current=True)
        self.assertTrue({"web-races", "apple-build", "metal"} <= set(mixed["targets"]))
        self.assertNotEqual(mixed["mac"], "none")

    def test_trusted_floor_restores_dropped_targets(self):
        expected = self.edit(SPEC, "tools/ci/targets.py")
        bad = dict(expected, targets=[], groups=[], execution={}, selected=["ci"], simulator=False)
        restored = impact.apply_floor(bad, expected)
        for key in ("selected", "targets", "groups", "simulator", "execution"):
            self.assertEqual(restored[key], expected[key])
        with self.assertRaises(ValueError):
            impact.apply_floor(bad, dict(expected, targets=["unknown"]))

    def test_public_node_format_adds_cli(self):
        plan = self.edit(PROJECT, change="export const format = 4;")
        self.assertTrue({"web", "mcp", "headless", "cli"} <= set(plan["selected"]))
        self.assertIn("cli-mac", plan["targets"])

    def test_missing_diff_and_missing_build_evidence(self):
        self.assertIn("web", self.edit(WEB, count=2)["selected"])
        Path("sdk/native/CMakeLists.txt").unlink()
        plan = self.edit(ANDROID)
        self.assertIn("windows", plan["selected"])

    def test_test_removal_requires_test_and_product(self):
        path = "runtime/input/tests/input_router_test.cpp"
        self.write(path, "assert(x);")
        self.start = self.commit()
        Path(path).unlink()
        plan = self.plan(self.start, self.commit())
        self.assertIn("input", plan["targets"])
        self.assertTrue(classify.CORE <= set(plan["selected"]))


class Graph(unittest.TestCase):
    def test_interfaces_and_generated_consumers(self):
        for path, lanes, tasks in (
                (SPEC, "rn apple macos android rnw", "jni rn-android rn-apple rnw-link"),
                ("sdk/native/include/axiom/native.h", "windows cli headless web android apple rnw",
                 "native-abi jni rn-android rn-apple rnw-link apple-build"),
                ("demos/react-native/src/AxiomSelectionPopupNativeComponent.ts", "rn rnw", "rnw-link"),
                ("sdk/windows/include/axiom/api.h", "windows rnw ci", "rnw-link"),
                ("sdk/web/axiom.d.mts", "rn mcp web plugin", ""),
                ("sdk/protocol/descriptor.pb", "protocol_package", "protocol"),
                ("schema/axiom/v1/proto/x.proto", "windows rn cli web core", "native-abi protocol jni"),
                ("tools/command-contract/generate.py", "rn mcp web cli", "commands"),
                ("runtime/ink/assets/new.sksl", "windows web android apple", "materials"),
                ("packages/axiom-mcp/headless/owner.mjs", "headless web mcp", "project-roundtrip project-node"),
                ("packages/axiom-mcp/headless/managed-web.mjs", "headless web", "project-roundtrip"),
                ("packages/axiom-mcp/headless/managed-web/app.mjs", "headless web", "project-roundtrip"),
                ("packages/axiom-mcp/test/managed-web-races.test.mjs", "mcp web", "web-races"),
                ("runtime/interaction/include/canvas/interaction/selection_session.hpp", "core web", "selection"),
                ("docs/api/canvas_runtime_api_v1.manifest.json", "ci docs", "")):
            with self.subTest(path=path):
                selected, chosen, _ = targets.propagate(targets.owner(path))
                self.assertTrue(set(lanes.split()) <= selected)
                self.assertTrue(set(tasks.split()) <= chosen)
        self.assertNotIn("mcp", targets.propagate("webgl")[0])
        self.assertNotIn("cli", targets.propagate("headless")[0])
        self.assertNotIn("rn-apple", targets.propagate("rnw-module")[1])

    def test_cycles_and_deduplication(self):
        with patch.dict(targets.CONSUMERS, editor=targets.Boundary("core", consumers=("selection-port",))):
            selected, tasks, trace = targets.propagate("selection-port")
            self.assertEqual(selected, {"core", "web"})
            self.assertEqual(tasks, {"selection"})
            self.assertEqual(len(trace), 2)
        self.assertEqual(targets.expand_tasks(["rn-android", "jni"]), ["jni", "rn-android"])
        with patch.dict(targets.PREREQUISITES, jni=("rn-android",)):
            with self.assertRaises(ValueError):
                targets.configuration()
        for tasks, selected in ((["jni", "jni"], ["android"]), (["jni"], []),
                                (["rn-android"], ["rn", "android"]), (["bogus"], []),
                                (["cli-mac"], ["cli"]), ("", ["docs"])):
            with self.assertRaises(ValueError):
                targets.validate(tasks, selected)

    def test_policy_and_executor_boundaries(self):
        workflow = (ROOT / ".github/workflows/pr-gate.yml").read_text()
        self.assertEqual(workflow.count("name: Validate selected jobs"), 1)
        self.assertIn('set(floor["targets"]) <= set(plan["targets"])', workflow)
        self.assertIn("trusted executor or prerequisite changed", workflow)
        self.assertIn("target_linux", workflow.split("  pr-gate:")[-1].split("runs-on:")[0])
        for job, file in (("rnw", "p1-windows-native"), ("sdk", "ci-sdk"),
                          ("target_linux", "pr-gate"), ("protocol_package", "pr-gate"),
                          ("android_adapter", "g0-platform-adapters")):
            contents = (ROOT / (".github/workflows/" + file + ".yml")).read_text()
            if job == "rnw":
                self.assertIn("contains(fromJSON(inputs.pr_targets), 'windows-link') && 'windows_native' || 'rnw'", contents)
            else:
                self.assertIn("tools.ci.target_checks " + job, contents)
            self.assertIn("target_proof", contents)
        self.assertNotIn("tools/ci/target_checks.py", classify.PR_PLAN_INPUTS)
        with tempfile.TemporaryDirectory() as d:
            policy = Path(d) / "config.json"
            data = json.loads(targets.POLICY.read_bytes())
            data["modules"]["metal"] = "disabled"
            policy.write_text(json.dumps(data))
            with patch.object(targets, "POLICY", policy), self.assertRaises(ValueError):
                targets.configuration()


class Evidence(unittest.TestCase):
    source = dict(run="84", attempt=2, merge="1" * 40, tree="2" * 40)

    def setUp(self):
        self.selected, tasks, _ = targets.propagate("executors")
        ordered = targets.combine(self.selected, tasks)
        self.selected = sorted(self.selected)
        plan = dict(self.source, selected=self.selected, tasks=ordered, mac="headless",
                    policy=targets.digest(), simulator=True, apple_targets=sorted(apple_targets.ALL))
        outputs = dict(plan=json.dumps(plan), selected=json.dumps(self.selected),
                       targets=json.dumps(ordered), groups=json.dumps(targets.groups(ordered)),
                       mac="headless", simulator="true", apple_targets=json.dumps(plan["apple_targets"]))
        self.needs = {"classify": dict(result="success", outputs=outputs)}
        for executor in targets.groups(ordered):
            proof = dict(self.source, executor=executor, passed=targets.subset(executor, ordered))
            job = "headless" if executor == "mac" else executor
            self.needs[job] = dict(result="success", outputs=dict(target_proof=json.dumps(proof)))

    def check(self, needs):
        targets.check_receipts(self.selected, needs, dict(self.source, attempt=3))

    def test_complete_bundle_and_independent_obligations(self):
        self.check(self.needs)
        for job in self.needs.keys() - {"classify"}:
            needs = copy.deepcopy(self.needs)
            for state in ("skipped", "cancelled", "failure"):
                needs[job]["result"] = state
                with self.assertRaises(ValueError):
                    self.check(needs)
            needs[job]["result"] = "success"
            proof = json.loads(needs[job]["outputs"].pop("target_proof"))
            with self.assertRaises(KeyError):
                self.check(needs)
            for missing in proof["passed"]:
                with self.subTest(job=job, missing=missing), self.assertRaises(ValueError):
                    partial = [t for t in proof["passed"] if t != missing]
                    needs[job]["outputs"]["target_proof"] = json.dumps(dict(proof, passed=partial))
                    self.check(needs)
            for wrong in (dict(merge="0"*40), dict(run="12"), dict(tree="3"*40), dict(attempt=1),
                          dict(attempt=4), dict(attempt=True), dict(executor="other"),
                          dict(passed=proof["passed"] + ["unselected"]), dict(passed=proof["passed"]*2)):
                with self.subTest(job=job, wrong=wrong), self.assertRaises(ValueError):
                    needs[job]["outputs"]["target_proof"] = json.dumps(dict(proof, **wrong))
                    self.check(needs)

    def test_missing_execution_does_not_generate_a_receipt(self):
        env = {"PR_TARGETS": '["project-node","control"]'}
        with patch.dict(checks.os.environ, env), patch.object(targets, "identity", return_value=self.source), \
                patch.object(checks, "linux", return_value={"project-node"}), \
                patch.object(targets, "emit") as emit, self.assertRaises(ValueError):
            checks.main("target_linux")
        emit.assert_not_called()

    def test_node_failure_preserves_exit_and_reports_only_safe_tap_fields(self):
        report = """not ok 1 - private test title
  location: '/private/checkout/managed-web.test.mjs:44:1'
  error: 'HOST_FAILED'
  code: 'ERR_TEST_FAILURE'
  stack: |-
    Interface.<anonymous> (file:///private/checkout/managed-web.test.mjs:27:176)
not ok 2 - private title
  error: "ENOENT: no such file or directory, stat '/private/install/axiom.wasm'"
  code: 'ENOENT'
  expected: 200
  actual: 404
  operator: 'strictEqual'
  actual: 'private project bytes'
# Managed Web pairing: 0123456789abcdef
::warning::private message"""
        failure = subprocess.CalledProcessError(7, ["node"], output=report, stderr="private stderr")
        env = {"PR_TARGETS": '["project-node","project-roundtrip"]'}
        browser = SimpleNamespace(stdout="# pass 1\n# fail 0\n# skipped 0\n# cancelled 0\n# todo 0\n")
        with tempfile.TemporaryDirectory() as tmp, patch.dict(checks.os.environ, env), \
                patch.object(targets, "identity", return_value=self.source), patch.object(targets, "emit") as emit, \
                patch.object(checks, "OUT", Path(tmp)), patch.object(checks, "Path", return_value=Path(tmp)), \
                patch.object(checks, "run", side_effect=[browser, failure]) as run, \
                patch.object(checks.sys, "stderr", new_callable=io.StringIO) as diagnostics:
            (Path(tmp) / "headless-sdk").mkdir()
            with patch.object(checks.sys, "stdout", diagnostics), \
                    self.assertRaises(subprocess.CalledProcessError) as raised:
                checks.main("mac")
        self.assertIn("packages/axiom-mcp/test/managed-web.test.mjs", run.call_args.args)
        self.assertNotIn("packages/axiom-mcp/test/managed-web-races.test.mjs", run.call_args.args)
        emit.assert_not_called()
        self.assertIs(raised.exception, failure)
        for field in ("HOST_FAILED", "ERR_TEST_FAILURE", "ENOENT", "managed-web.test.mjs:27:176",
                      "expected: 200", "actual: 404", "strictEqual"):
            self.assertIn(field, diagnostics.getvalue())
        self.assertNotRegex(diagnostics.getvalue(), "private|0123456789abcdef|::warning::")

    def test_node_tests_require_a_nonempty_run_without_skips(self):
        tap = "# pass 1\n# skipped 0\n# fail 0\n# cancelled 0\n# todo 0\n"
        for invalid in ("", tap.replace("pass 1", "pass 0"), tap.replace("skipped 0", "skipped 1")):
            with patch.object(checks, "run", return_value=SimpleNamespace(stdout=invalid)), \
                    self.assertRaisesRegex(ValueError, "skipped or empty"):
                checks.node_tests("managed-web.test.mjs")

    def test_windows_step_uses_only_visible_imports_before_receipting(self):
        # Run the workflow entry with both plans. Use the runner C++ compiler
        # for preprocessing and syntax, substituting only Windows link/runtime.
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp).resolve()
            install = out / "p1-native-install"
            (install / "bin").mkdir(parents=True)
            (install / "bin/axiom.dll").touch()
            include = install / "include"
            (include / "axiom").mkdir(parents=True)
            header = include / "axiom/native.h"
            original = (ROOT / "sdk/native/include/axiom/native.h").read_text()
            imports = (ROOT / "sdk/native/exports.txt").read_text().replace("_axiom_native_", "axiom_native_")
            flags = ["c++", "-std=c++20", "-I" + str(include)]
            output = out / "outputs"

            def invoke(tool, *args, cwd, **kwargs):
                if tool == "cl.exe":
                    self.assertIn("/I" + str(include), args)
                    if "/EP" in args:
                        return subprocess.run([*flags, "-E", "-P", args[-1]], cwd=cwd, check=True, **kwargs)
                    self.assertIn(install / "lib/axiom.lib", args)
                    return subprocess.run([*flags, "-fsyntax-only", "probe.cpp"], cwd=cwd, check=True)
                if tool == "dumpbin.exe":
                    return SimpleNamespace(stdout=imports if fault != "dll" else imports.replace("axiom_native_close", ""))
                self.assertEqual((tool, args), (cwd / "probe.exe", (install / "assets",)))
                if fault == "init":
                    raise subprocess.CalledProcessError(1, str(tool))

            for executor, tasks in (("rnw", ["native-link", "rnw-link"]), ("windows_native", ["windows-link"])):
                env = {"PR_TARGETS": json.dumps(tasks), "GITHUB_OUTPUT": str(output)}
                for fault in ["header", "dll", "init", None] + (["host"] if executor == "rnw" else []):
                    output.write_text("")
                    header.write_text(original.replace("axiom_native_close", "removed") if fault == "header" else original)
                    with self.subTest(executor=executor, fault=fault), patch.dict(checks.os.environ, env), \
                            patch.object(checks, "OUT", out), patch.object(checks, "run", side_effect=invoke), \
                            patch.object(targets, "identity", return_value=self.source), \
                            patch("tools.release.native_package.validate_install"), patch.object(checks, "rnw") as host:
                        if fault == "host":
                            host.side_effect = ValueError("missing host")
                        if fault:
                            with self.assertRaises(subprocess.CalledProcessError if fault == "init" else ValueError):
                                checks.main(executor)
                            self.assertEqual(output.read_text(), "")
                        else:
                            checks.main(executor)
                            self.assertEqual(host.call_count, int(executor == "rnw"))
                            self.assertEqual(json.loads(output.read_text().split("=", 1)[1]),
                                             dict(self.source, executor=executor, passed=tasks))

    def test_legacy_apple_receipt_requires_both_hosts(self):
        with patch.dict(checks.os.environ, PR_TARGETS='["rn-apple"]'), \
                patch.object(targets, "identity", return_value=self.source), \
                patch.object(targets, "emit") as emit, patch.object(checks, "rn_host") as host:
            host.side_effect = [None, ValueError("missing macOS host")]
            with self.assertRaisesRegex(ValueError, "missing macOS host"):
                checks.main("mac")
            emit.assert_not_called()
            host.side_effect = None
            host.reset_mock()
            checks.main("mac")
            self.assertEqual([call.args[0] for call in host.call_args_list], ["ios", "macos"])
            self.assertEqual(emit.call_args.args[1]["passed"], ["rn-apple"])

    def test_android_emulator_needs_the_current_build_and_selected_bridge(self):
        env = {"PR_TARGETS": '["jni","rn-android"]'}
        build = dict(source=self.source, abis=["android-arm64-v8a", "android-x86_64"], rn=True)
        with patch.dict(checks.os.environ, env), patch.object(targets, "identity", return_value=self.source), \
                patch.object(targets, "emit") as emit:
            for wrong in (dict(abis=["android-arm64-v8a"]), dict(rn=False),
                          dict(source=dict(self.source, tree="b"*40))):
                with patch.object(checks, "read", side_effect=[self.source, dict(build, **wrong)]), \
                        self.assertRaises(ValueError):
                    checks.main("android_adapter")
            emit.assert_not_called()
            with patch.object(checks, "read", side_effect=[self.source, build]):
                checks.main("android_adapter")
            self.assertEqual(emit.call_args.args[1]["passed"], ["jni", "rn-android"])

    def test_invalid_plan_or_dispatch(self):
        outputs = self.needs["classify"]["outputs"]
        for field in ("targets", "groups", "simulator", "selected", "mac", "apple_targets"):
            with self.subTest(field=field), patch.dict(outputs, {field: "[]"}), self.assertRaises(ValueError):
                self.check(self.needs)
        plan = json.loads(outputs["plan"])
        for wrong in (dict(tree="f"*40), dict(merge="e"*40), dict(policy="stale"), dict(attempt=0),
                      dict(simulator=1), dict(tasks=[]), dict(selected=["docs"])):
            outputs["plan"] = json.dumps(dict(plan, **wrong))
            with self.assertRaises(ValueError):
                self.check(self.needs)

    def test_real_object_and_context_restore_required(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(checks, "OUT", Path(directory)):
            build = checks.OUT / "ci-build-web"
            obj = build / "obj/webgl_surface_backend.cpp.o"
            obj.parent.mkdir(parents=True)
            cache = build / "CMakeCache.txt"
            cache.write_text("AXIOM_BUILD_JS_SDK:BOOL=ON\nCANVAS_RENDER_ENABLE_SKIA_HEADLESS:BOOL=ON\nEmscripten.cmake\n")
            (build / ".ninja_log").write_text("0\t1\t2\tobj/webgl_surface_backend.cpp.o\t3\n")
            browser = build / "js-browser.json"
            result = dict(status="PASS", results=["actual WebGL loss extension"])
            browser.write_text(json.dumps(dict(exitCode=0, result=result)))
            with self.assertRaisesRegex(ValueError, "missing object"):
                checks.webgl()
            obj.write_bytes(b"object")
            with self.assertRaisesRegex(ValueError, "context loss"):
                checks.webgl()
            result["results"].append("context restore preserves canonical objects")
            browser.write_text(json.dumps(dict(exitCode=0, result=result)))
            checks.webgl()
            cache.write_text(cache.read_text().replace("=ON", "=OFF"))
            with self.assertRaisesRegex(ValueError, "missing AXIOM"):
                checks.webgl()

    def test_android_producer_must_match_install_and_merge(self):
        from tools.ci.pr_mac import files
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            target = "android-x86_64"
            sdk = path / ("ci-native-install-" + target)
            sdk.mkdir()
            library = sdk / "libaxiom.so"
            library.write_bytes(b"library")
            manifest = dict(format="axiom-ci-native-verification-v1", target=target,
                            source_revision=self.source["merge"], run_id=self.source["run"], run_attempt="1",
                            files=files(sdk), qualification="NOT_QUALIFIED")
            (path / ("ci-native-evidence-" + target + ".json")).write_text(json.dumps(manifest))
            self.assertEqual(checks.android_install(target, path, self.source), sdk)
            for changes in (dict(merge="0"*40), dict(run="83"), dict(attempt=0)):
                with self.assertRaises(ValueError):
                    checks.android_install(target, path, dict(self.source, **changes))
            library.write_bytes(b"changed")
            with self.assertRaises(ValueError):
                checks.android_install(target, path, self.source)

    def test_linux_runtime_requires_all_four_builds_and_tests(self):
        tasks = {"control", "selection", "input"}
        tests = {"DUIM1Control": "axiom_dui_m1_control_tests",
                 "G4EditorHistory": "axiom_editor_history_tests",
                 "G4InputRouter": "axiom_input_router_tests",
                 "G4SelectionSession": "axiom_selection_session_tests"}
        with tempfile.TemporaryDirectory() as tmp, patch.object(checks, "OUT", Path(tmp)), \
                patch.object(checks, "run"), patch.object(checks, "ctests") as ctests:
            build = Path(tmp) / "pr-runtime"
            (build / "obj").mkdir(parents=True)
            (build / "facts.json").write_text(json.dumps({"environment": {
                "AXIOM_SEMANTIC_RUNTIME_ROOT": tmp, "AXIOM_PROTOC": tmp}}))
            objects = [f"obj/{name}.cpp.o" for name in (
                "canvas_control_service", "editor_history", "input_router", "selection_session")]
            (build / ".ninja_log").write_text("".join(f"0\t1\t2\t{obj}\t3\n" for obj in objects))
            for obj in objects:
                (build / obj).write_bytes(b"object")
            self.assertEqual(checks.linux(tasks), tasks)
            ctests.assert_called_once_with(build, tests)
            for obj in objects:
                (build / obj).unlink()
                with self.subTest(obj=obj), self.assertRaisesRegex(ValueError, "missing object"):
                    checks.linux(tasks)
                (build / obj).write_bytes(b"object")

    def test_missing_skipped_or_duplicate_ctest_and_unregistered_shader(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            def fake(*args, **kwargs):
                if args[0] == "ctest":
                    (path / "pr-targets.xml").write_text("<testsuite>" + case + "</testsuite>")
            one = '<testcase name="G4InputRouter" status="run"/>'
            with patch.object(checks, "run", side_effect=fake), \
                    patch.object(checks.checked_ctest, "output", return_value=json.dumps(
                        {"tests": [{"name": "G4InputRouter", "command": ["axiom_input_router_tests"]}]}
                    )):
                for case in ("", one * 2, one.replace("run", "notrun"), one.replace("/>", "><skipped/></testcase>")):
                    with self.assertRaises(ValueError):
                        checks.ctests(path, checks.RUNTIME["input"])
                case = one
                checks.ctests(path, checks.RUNTIME["input"])
            with patch.object(checks, "run", return_value=SimpleNamespace(stdout="nothing")), \
                    patch.object(targets, "git", return_value=b"runtime/ink/new.sksl\0"), self.assertRaises(ValueError):
                checks.materials(path)

    def test_installed_rnw_outputs(self):
        with tempfile.TemporaryDirectory() as directory:
            mock_path = Path(directory)
            installed = mock_path / "node_modules/@mostorm/axiom-react-native-windows/native/windows/bin"
            installed.mkdir(parents=True)
            (installed / "axiom.dll").write_bytes(b"runtime")
            with patch.object(checks, "Path", return_value=mock_path), patch.object(checks, "specs"):
                for name in ("AxiomCanvasView.g.h", "AxiomSelectionPopup.g.h", "MostormAxiom.dll", "AxiomRNPhysical.exe"):
                    with self.assertRaisesRegex(ValueError, name):
                        checks.rnw()
                    (mock_path / name).write_bytes(b"output")
                checks.rnw()
