"""G5 PR selection, required receipts, and the build/discovery/execution boundary."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

from tools.ci import checked_ctest, g5, g5_modes, impact, target_checks, targets


ROOT = Path(__file__).resolve().parents[2]


class Routes(unittest.TestCase):
    def test_render_inputs_survive_the_no_mac_projection(self):
        for path in ("runtime/render/src/skia_renderer.cpp", "runtime/interaction/src/canvas_partial_erase.cpp",
                     "runtime/render/tests/temporary_retirement_wait_test.cpp", "runtime/render/CMakeLists.txt",
                     "verification/fixtures/g5/ur2b/finite-range-r1/finite-0.axsnap", "tools/ci/g5.py", "tools/ci/g5_modes.py"):
            with self.subTest(path=path):
                plan = impact.pr_dispatch(dict(selected=["web"], targets=[], reasons=[dict(path=path)]))
                self.assertEqual(plan["targets"], ["g5-linux", "g5-windows"])
                self.assertEqual(plan["groups"], ["g5_windows", "target_linux"])
                self.assertEqual(plan["mac"], "none")
        for lane in ("identity", "docs"):
            self.assertFalse(impact.pr_dispatch(dict(selected=[lane], targets=[]))["targets"])

    def test_both_platform_receipts_are_required(self):
        plan = impact.pr_dispatch(dict(selected=["core"], targets=[]))
        source = dict(run="42", merge="a"*40, tree="b"*40, attempt=1)
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "output"
            with patch.object(targets, "identity", return_value=source):
                targets.emit_plan(dict(plan, **source, target_policy=targets.digest()), {"GITHUB_OUTPUT": str(output)})
            outputs = dict(line.split("=", 1) for line in output.read_text().splitlines())
        outputs.update(selected='["core"]', mac="none", simulator="false")
        needs = {"classify": dict(outputs=outputs)}
        for group in plan["groups"]:
            receipt = dict(source, executor=group, passed=targets.subset(group, plan["targets"]))
            needs[group] = dict(result="success", outputs=dict(target_proof=json.dumps(receipt)))
        targets.check_receipts(["core"], needs, source)
        for task in plan["targets"]:
            with self.assertRaises(ValueError):
                targets.validate([task], plan["selected"])
        for group in plan["groups"]:
            for state in ("skipped", "failure", "cancelled"):
                with self.subTest(group=group, state=state), self.assertRaises(ValueError):
                    targets.check_receipts(["core"], needs | {group: dict(needs[group], result=state)}, source)
            with self.assertRaises(KeyError):
                targets.check_receipts(["core"], needs | {group: dict(result="success", outputs={})}, source)

    def test_real_workflows_use_the_gated_executors(self):
        workflows = ROOT / ".github/workflows"
        pr = (workflows / "pr-gate.yml").read_text()
        for job in ("target_linux", "g5_windows"):
            self.assertIn(job, pr.split("  pr-gate:\n")[1].split("runs-on:")[0])
            self.assertIn("tools.ci.target_checks " + job, pr)
        self.assertIn("PR Mac dispatch forbidden", pr)
        self.assertNotIn("g5_apple", pr)
        native = (workflows / "rn-execute.yml").read_text()
        step = native.split("      - name: Run G5 Metal", 1)[1].split("      - name:", 1)[0]
        self.assertIn("runner.environment == 'self-hosted' && steps.semantic.outcome == 'success'", step)
        self.assertIn("working-directory: a${{ github.run_id }}", step)
        self.assertIn("python -m tools.ci.target_checks g5_apple", step)
        self.assertNotIn("continue-on-error", step)
        self.assertIn('steps["g5_apple"]["outcome"] != "success"', native)

    def test_blocking_routes_use_only_core_modes(self):
        forbidden = {"G5RenderCache", "G5MaskPrimitiveSharing_renderer", "G5PreparedBodyIndex",
                     "G5CanonicalLatencyBodyMaterial", "G5PostworkerRenderReuse-warm",
                     "G5PostworkerRenderReuse-leases", "G5ObjectInteractionDenseMixed",
                     "G5DesktopRenderBudgetArea", "G5MaskPrimitiveSharing_reverse"}
        for suite in (g5.CPU, g5.HEADLESS, g5.APPLE):
            self.assertFalse(forbidden & suite.keys())
            self.assertNotIn("axiom_render_cache_tests", suite.values())
            self.assertFalse(any("Pixels" in name for name in suite))
        for suite in (g5.HEADLESS, g5.APPLE):
            self.assertTrue({"G5CpuContourReuse", "G5MaskPrimitiveSharing_lifetime",
                             "G5RenderMemoryBudget", "G5PreparedBodyIndexCore",
                             "G5TemporaryRetirementSafetyRaster", "G5NavigationMaskReuse_filled-core",
                             "G5NavigationMaskRepair_repair-interleaved-core"} <= suite.keys())
            args = g5_modes.arguments(Path("build"), suite)
            self.assertEqual(set(args), set(suite))
            for name in ("G5CpuContourReuse", "G5PreparedBodyIndexCore"):
                self.assertEqual(args[name], ["--core"])
        for mode in ("warm", "leases"):
            self.assertEqual(g5_modes.METAL["G5PostworkerRenderReuse-" + mode + "-core"][-1], "--core")

    def test_damage_work_requires_renderer_in_both_skia_suites(self):
        name = "G5IncrementalEraseDamage"
        for suite in (g5.HEADLESS, g5.APPLE):
            self.assertEqual(suite.get(name), "axiom_incremental_erase_damage_tests")
            self.assertEqual(g5_modes.arguments(Path("build"), suite)[name], [])
        self.assertNotIn(name, g5.CPU)
        self.assertIn("G5RenderDamage", g5.CPU)
        self.assertEqual(g5_modes.arguments(Path("build"), g5.APPLE)["G5CanonicalLatencyBodyCore"], ["--core"])

    def test_each_required_name_survives_independently_of_cmake_and_driver_map(self):
        for lane, cases in (("linux", g5.CPU), ("windows", g5.HEADLESS), ("apple", g5.APPLE)):
            g5_modes.require_suite(lane, cases)
            for removed in cases:
                with self.subTest(lane=lane, removed=removed), self.assertRaisesRegex(ValueError, removed):
                    g5_modes.require_suite(lane, {k: v for k, v in cases.items() if k != removed})

    def test_capabilities(self):
        self.assertTrue({"G5GpuRetirementContract", "G5TileWork", "G5UR2CAtomicRecovery"} <= g5.CPU.keys())
        self.assertTrue(g5.CPU.keys() < g5.HEADLESS.keys())
        self.assertIn("G5CpuLocalExactIdentity", g5.HEADLESS)
        self.assertTrue({"SDKAppleHost", "NearHubAppleQualification", "G5TemporaryRetirementSafety",
                         "G5CanonicalLatencyBodyCore"} <= g5.APPLE.keys() - g5.HEADLESS.keys())


class Execution(unittest.TestCase):
    def test_reject_stale_or_wrong_driver_and_empty_inventory(self):
        driver = {"G5TileWork": "axiom_tile_work_tests"}
        for tests in ([], [{"name": "G5TileWork"}], [{"name": "G5TileWork", "command": ["other"]}],
                      [{"name": "G5TileWork", "command": ["axiom_tile_work_tests"],
                        "properties": [{"name": "DISABLED", "value": True}]}]):
            with tempfile.TemporaryDirectory() as tmp, patch.object(target_checks, "run") as run, \
                    patch.object(checked_ctest, "output", return_value=json.dumps(dict(tests=tests))):
                stale = Path(tmp) / "pr-targets.xml"
                stale.write_text('<testsuite><testcase name="G5TileWork" status="run"/></testsuite>')
                with self.assertRaises(ValueError):
                    target_checks.ctests(Path(tmp), driver)
                self.assertFalse(stale.exists())
                self.assertEqual(run.call_count, 1)
                self.assertEqual(run.call_args.args[-1], "axiom_tile_work_tests")
        with self.assertRaises(ValueError):
            target_checks.ctests(Path("."), {})

    def test_complete_modes_include_paths_and_arguments_in_order(self):
        base = Path("out/g5-headless")
        modes = g5_modes.arguments(base, g5.HEADLESS)
        name = "G5CpuLocalExactCornerContact"
        driver = g5.HEADLESS[name] + (".exe" if os.name == "nt" else "")
        output = (base.resolve() / "runtime/render/cpu-local-corner-contact.json").as_posix()
        expected = [output, "--corner-contact"]
        self.assertEqual(modes[name], expected)
        self.assertNotIn("G5RenderCache", modes)
        for args in (expected, expected[::-1], expected[:1], ["different.json", expected[1]], expected + ["extra"]):
            cases = [{"name": name, "command": [driver, *args]}]
            with self.subTest(args=args), patch.object(checked_ctest, "output", return_value=json.dumps(dict(tests=cases))):
                def discover():
                    return checked_ctest.discover([], {name}, 1, drivers=g5.HEADLESS, arguments=modes)
                if args == expected:
                    self.assertEqual(discover(), {name})
                else:
                    with self.assertRaisesRegex(ValueError, "arguments"):
                        discover()

    def test_an_unrelated_runtime_test_cannot_cover_an_empty_g5_selection(self):
        with patch.dict(target_checks.RUNTIME, {"g5-linux": {}}), patch.object(target_checks, "run") as run, \
                self.assertRaisesRegex(ValueError, "empty runtime CTest selection for g5-linux"):
            target_checks.linux(["selection", "g5-linux"])
        run.assert_not_called()

    def test_real_ctest_build_filter_and_junit(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build"
            (root / "main.cpp").write_text("int main(int argc, char**) {return argc == 2 ? 0 : 1;}\n")
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.21)\nproject(Probe CXX)\nenable_testing()\n"
                "add_executable(shared_driver main.cpp)\n"
                "add_test(NAME G5Probe COMMAND shared_driver a)\n"
                "add_test(NAME G5Probe-mode COMMAND shared_driver b)\n"
                "add_test(NAME G5Probe-unselected COMMAND shared_driver)\n")
            subprocess.run(["cmake", "-S", root, "-B", build, "-G", "Ninja"], check=True)
            required = {"G5Probe": "shared_driver", "G5Probe-mode": "shared_driver"}
            target_checks.ctests(build, required)
            cases = ET.parse(build / "pr-targets.xml").findall(".//testcase")
            self.assertEqual(sorted(c.get("name") for c in cases), sorted(required))
            # Simulate a second, narrower execution filter after correct discovery.
            # CTest itself still exits successfully and produces a nonempty report.
            run = target_checks.run

            def drop_mode(*args):
                args = list(args)
                if args[0] == "ctest":
                    args[args.index("-R") + 1] = "^G5Probe$"
                return run(*args)

            with patch.object(target_checks, "run", side_effect=drop_mode), \
                    self.assertRaisesRegex(ValueError, "Missing, skipped or failed"):
                target_checks.ctests(build, required)
            with self.assertRaises(ValueError):
                target_checks.ctests(build, required | {"G5Missing": "shared_driver"})
            with self.assertRaises(subprocess.CalledProcessError):
                target_checks.ctests(build, {"G5Probe-unselected": "shared_driver"})

    def test_real_same_driver_wrong_mode_or_inverted_result_cannot_pass(self):
        # The driver deliberately accepts both modes. An exit code alone cannot
        # distinguish the snapshot scenario from the promised payload scenario.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build"
            (root / "main.cpp").write_text(
                '#include <string_view>\nint main(int argc, char** argv) {\n'
                ' return argc > 1 && std::string_view(argv[1]) == "--payload" ? 3 : 0;\n}\n')
            project = ("cmake_minimum_required(VERSION 3.21)\nproject(Probe CXX)\nenable_testing()\n"
                       "add_executable(axiom_shared_scene_tests main.cpp)\n")
            name = "G5SharedScenePayload"
            for args, prop in (("--snapshot", ""), ("", ""), ("--snapshot --payload", ""),
                               ("--payload", "WILL_FAIL TRUE"), ("--payload", 'PASS_REGULAR_EXPRESSION ".*"')):
                with self.subTest(args=args, prop=prop):
                    (root / "CMakeLists.txt").write_text(
                        project + f"add_test(NAME {name} COMMAND axiom_shared_scene_tests {args})\n"
                        + (f"set_tests_properties({name} PROPERTIES {prop})\n" if prop else ""))
                    subprocess.run(["cmake", "-S", root, "-B", build, "-G", "Ninja"], check=True)
                    with self.assertRaises(ValueError):
                        target_checks.ctests(build, {name: "axiom_shared_scene_tests"})

    def test_removing_from_both_windows_inventory_and_ctest_is_not_success(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build"
            (root / "main.cpp").write_text("int main(){return 0;}\n")
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.21)\nproject(Probe CXX)\nenable_testing()\n"
                "add_executable(axiom_tile_work_tests main.cpp)\n"
                "add_test(NAME G5TileWork COMMAND axiom_tile_work_tests)\n")
            subprocess.run(["cmake", "-S", root, "-B", build, "-G", "Ninja"], check=True)
            with patch.dict(os.environ, PR_TARGETS='["g5-linux","g5-windows"]'), \
                    patch.object(targets, "identity", return_value={}), patch.object(targets, "emit") as emit, \
                    patch.object(g5, "configure", return_value=build), \
                    patch.dict(g5.HEADLESS, {"G5TileWork": "axiom_tile_work_tests"}, clear=True), \
                    self.assertRaisesRegex(ValueError, "G5CpuContourReuse"):
                target_checks.main("g5_windows")
            emit.assert_not_called()

    def test_release_apple_keeps_compile_and_host_failures_blocking(self):
        for error in (subprocess.CalledProcessError(1, "cmake"), ValueError("missing SDKAppleHost")):
            with self.subTest(error=error), patch.object(g5, "configure", return_value=Path("build")), \
                    patch.object(target_checks, "ctests", side_effect=error) as invoke, \
                    self.assertRaises(type(error)):
                target_checks.main("g5_apple")
            invoke.assert_called_once_with(Path("build"), g5.APPLE)

    def test_no_receipt_after_executor_failure(self):
        with patch.dict(os.environ, PR_TARGETS='["g5-linux","g5-windows"]'), \
                patch.object(targets, "identity", return_value={}), patch.object(targets, "emit") as emit, \
                patch.object(g5, "configure", return_value=Path("build")), \
                patch.object(target_checks, "ctests", side_effect=ValueError("missing test")), \
                self.assertRaises(ValueError):
            target_checks.main("g5_windows")
        emit.assert_not_called()
