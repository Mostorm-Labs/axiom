"""Small real process groups and deliberately incompatible local receipts."""
from contextlib import contextmanager, nullcontext
from itertools import product
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

from tools.ci import mac_consumers as suites, mac_schedule as schedule, pr_mac, verify_native_sdk, web_receipt


def child(role, code):
    return role, [sys.executable, "-c", code], {}


@contextmanager
def workspace():
    previous = Path.cwd()
    with tempfile.TemporaryDirectory() as tmp:
        try:
            os.chdir(tmp)
            yield
        finally:
            os.chdir(previous)


@unittest.skipUnless(hasattr(os, "killpg"), "POSIX hosted Mac process groups")
class Workers(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "darwin" and shutil.which("node"), "requires macOS Node")
    def test_reviewed_group(self):
        with workspace(), patch.object(schedule.subprocess, "check_output", side_effect=AssertionError):
            def run(role, script, timeout=5):
                Path("probe.cjs").write_text(script)
                entry = (role, ["node", "--test", "probe.cjs"], {})
                return schedule.supervise([[entry]], False, timeout, reviewed_tests=True)

            Path("tools/ci").mkdir(parents=True)
            shutil.copyfile(Path(schedule.__file__).with_name("mac_report.mjs"), "tools/ci/mac_report.mjs")
            schedule.OUT.mkdir()
            Path("probe.cjs").write_text("const {describe,it}=require('node:test'); describe('suite',()=>it('ok',()=>{}))")
            paths = {"probe.cjs": 1}  # The enclosing suite must not count as a test.
            for role in ("headless", "browser"):
                entry = schedule.tests(role, paths, 1, {"merge": "fixture"})
                schedule.supervise([[entry]], False, reviewed_tests=True)
                self.assertEqual(schedule.counts(role, paths), paths)
            with patch.object(schedule.time, "sleep", side_effect=lambda _: os.kill(os.getpid(), signal.SIGTERM)), \
                    self.assertRaises(InterruptedError):
                run("headless", "setInterval(() => {}, 1000)")
            with self.assertRaises(subprocess.CalledProcessError):
                run("browser", "process.exit(7)")
            with self.assertRaises(TimeoutError):
                run("browser", "require('fs').writeFileSync('pid', String(process.pid));"
                    "process.on('SIGTERM', () => {}); setInterval(() => {}, 1000)", 2)
            with self.assertRaises(ProcessLookupError):
                os.kill(int(Path("pid").read_text()), 0)

    @unittest.skipUnless(sys.platform == "darwin" and shutil.which("node"), "requires macOS Node")
    def test_reviewed_cleanup_preserves_test_failure(self):
        with workspace():
            entry = ("headless", ["node", "--test", "probe.cjs"], {})
            for code, error in (("process.exit(7)", subprocess.CalledProcessError),
                                ("setInterval(() => {}, 1000)", TimeoutError),
                                ("process.exit(0)", PermissionError)):
                Path("probe.cjs").write_text(code)
                stop = schedule.stop

                def denied(processes, send):
                    stop(processes, send)
                    if processes:
                        raise PermissionError("cleanup denied")

                with patch.object(schedule, "stop", denied), self.assertRaises(error) as caught:
                    schedule.supervise([[entry]], False, 1 if error is TimeoutError else 10, reviewed_tests=True)
                if error is not PermissionError:
                    self.assertIsInstance(caught.exception.__cause__, PermissionError)
                if error is subprocess.CalledProcessError:
                    # node --test reports the suite status, not the worker's exit(7).
                    self.assertEqual(caught.exception.returncode, 1)

    @unittest.skipUnless(sys.platform == "darwin" and shutil.which("node"), "requires macOS Node")
    def test_reviewed_reaps_worker_after_suite_exit(self):
        with workspace():
            Path("worker.cjs").write_text("""
                process.on('SIGTERM', () => {});
                require('fs').writeFileSync('worker.pid', String(process.pid));
                setTimeout(() => {}, 15000);
            """)
            Path("probe.cjs").write_text("""
                const fs = require('fs');
                require('child_process').spawn(process.execPath, ['worker.cjs'], {stdio:'ignore'}).unref();
                setInterval(() => { if (fs.existsSync('worker.pid')) process.exit(7); }, 10);
            """)
            entry = ("browser", ["node", "--test", "probe.cjs"], {})
            with self.assertRaises(subprocess.CalledProcessError) as failure:
                schedule.supervise([[entry]], False, 10, reviewed_tests=True)
            self.assertEqual(failure.exception.returncode, 1)
            with self.assertRaises(ProcessLookupError):
                os.kill(int(Path("worker.pid").read_text()), 0)

    def test_group_cleanup_is_scoped(self):
        with self.assertRaises(ValueError):
            schedule.supervise([[child("device", "pass")]], False, reviewed_tests=True)
        with patch.object(os, "killpg", side_effect=PermissionError), self.assertRaises(PermissionError):
            schedule.signal_test_groups([SimpleNamespace(pid=123)], signal.SIGTERM)

    def test_two_chains_and_serial_switch(self):
        self.assertEqual(schedule.budget(10, 16, "auto"), (True, 6, 3))
        self.assertEqual(schedule.budget(3, 7, "auto"), (True, 2, 2))
        for args in ((2, 16, "auto"), (10, 4, "auto"), (10, 16, "serial")):
            self.assertFalse(schedule.budget(*args)[0])
        with self.assertRaises(ValueError):
            schedule.budget(10, 16, "unbounded")
        for parallel in (False, True):
            with workspace(), patch.dict(os.environ, GITHUB_OUTPUT="never", GH_TOKEN="never"):
                disk = "from pathlib import Path; import os; "
                first = child("device", disk + "Path('one').write_text(os.environ['TMPDIR']); "
                               "assert 'GITHUB_OUTPUT' not in os.environ and 'GH_TOKEN' not in os.environ")
                last = child("simulator", disk + "assert Path('one').exists(); Path('two').touch()")
                stage = child("headless", disk + "Path('test').write_text(os.environ['TMPDIR'])"
                              + ("" if parallel else "; assert Path('two').exists()"))
                observed = schedule.supervise([[first, last], [stage]], parallel, timeout=10)
                self.assertEqual(set(observed), {"device", "simulator", "headless"})
                self.assertNotEqual(Path("one").read_text(), Path("test").read_text())
                self.assertFalse(Path(Path("one").read_text()).exists())

    def test_independent_chain_survives_failure(self):
        for parallel in (True, False):
            with workspace():
                with self.assertRaises(subprocess.CalledProcessError) as failure:
                    schedule.supervise([[child("device", "raise SystemExit(7)"),
                                     child("late", "open('late','w').close()")],
                                    [child("headless", "import time; time.sleep(.25); open('done','w').close()")]],
                                   parallel)
                self.assertEqual(failure.exception.returncode, 7)
                self.assertTrue(Path("done").exists())
                self.assertFalse(Path("late").exists())

    def test_nonzero_timeout_and_termination_reap_children_and_stop_successors(self):
        sleeper = "import time; time.sleep(60)"
        fork = ("import subprocess,sys,os,signal,time,pathlib; "
                "signal.signal(signal.SIGTERM,signal.SIG_IGN); "
                # Ninja runs compiler commands in groups separate from its own.
                f"p=subprocess.Popen([sys.executable,'-c',{sleeper!r}],preexec_fn=os.setpgrp); "
                "pathlib.Path('pid').write_text(str(p.pid)); time.sleep(60)")
        ready = ("import os,signal,time,pathlib;\n"
                 "while not pathlib.Path('pid').is_file(): time.sleep(.01)\n")
        for action, error in (("raise SystemExit(7)", subprocess.CalledProcessError),
                              ("os.kill(os.getppid(),signal.SIGTERM)", InterruptedError),
                              ("time.sleep(60)", TimeoutError)):
            with workspace():
                with self.assertRaises(error):
                    schedule.supervise([[child("device", fork), child("late", "open('late','w').close()")],
                                        [child("headless", ready + action)]], True,
                                       timeout=1 if error is TimeoutError else 2)
                self.assertFalse(Path("late").exists())
                pid = int(Path("pid").read_text())
                # Container PID 1 can defer orphan reaping. A zombie owns no resources.
                for _ in range(40):
                    state = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)],
                                           text=True, capture_output=True).stdout.strip()
                    if not state or state.startswith("Z"):
                        break
                    time.sleep(.05)
                else:
                    self.fail("live descendant after cancellation")

    def test_cancel_at_join_still_blocks_success(self):
        def cleanup(processes):
            if not processes:
                os.kill(os.getpid(), signal.SIGTERM)

        with patch.object(schedule, "stop", side_effect=cleanup), self.assertRaises(InterruptedError):
            schedule.supervise([[child("inputs-next", "pass")]], False)


class SDKWaves(unittest.TestCase):
    source = dict(run="12", attempt=2, merge="a" * 40, tree="b" * 40)
    large = (10, 16, 1)
    standard = (3, 7, 1)

    def inputs(self, roles, headless=False):
        selected = ["apple"] if set(roles) & schedule.IOS.keys() else []
        if headless:
            selected.extend(["headless", "web"])
        elif "native" in roles:
            selected.append("macos")
        return dict(SELECTION=json.dumps(selected), SIMULATOR=json.dumps("simulator" in roles),
                    APPLE_TARGETS=json.dumps(sorted(pr_mac.TARGETS[k] for k in roles)),
                    EARLY_DEVICE="success" if headless and len(roles) == 3 else "skipped",
                    PR_TARGETS='["w5-browser","w5-controller"]' if headless else "[]",
                    GITHUB_SHA=self.source["merge"], GITHUB_RUN_ATTEMPT="2", GITHUB_RUN_ID="12",
                    GITHUB_OUTPUT="outputs", GITHUB_STEP_SUMMARY="summary", MAC_EXECUTION="auto")

    def write_sdk(self, role):
        target = pr_mac.TARGETS[role]
        directory = schedule.OUT / ("ci-native-install-" + target)
        directory.mkdir(parents=True)
        (directory / "binary").write_text(target)
        apple = dict(platform=pr_mac.apple_build.SDK[target][1], arch="arm64", configuration="Release",
                     sdk_build="test", pch=pr_mac.apple_build.MODULES, pch_users=176, cache="cold",
                     toolchain=str(list(pr_mac.TARGETS).index(role)) * 64)
        data = dict(format="axiom-ci-native-verification-v1", target=target, tree=self.source["tree"],
                    source_revision=self.source["merge"], run_attempt="2", run_id="12", apple=apple,
                    qualification="NOT_QUALIFIED", files=pr_mac.files(directory))
        (schedule.OUT / f"ci-native-evidence-{target}.json").write_text(json.dumps(data))

    def test_selected_graphs_exactly_once_and_never_two_graphs_with_node(self):
        def launch(chains, parallel):
            commands = [task for chain in chains for task in chain]
            waves.append([task[0] for task in commands])
            if parallel:
                self.assertEqual([len(chain) for chain in chains], [1, 1])
                overlaps.append(waves[-1])
            for role, command, cap in commands:
                if role in pr_mac.TARGETS:
                    self.assertEqual(command[1:], ["tools/ci/verify_native_sdk.py", pr_mac.TARGETS[role]])
                    if parallel and "headless" in waves[-1]:
                        self.assertEqual(cap, {"AXIOM_PR_IOS_JOBS": "6" if host == self.large else "2"})
                    elif paired and role in roles[:2]:
                        self.assertEqual(cap, {"AXIOM_PR_PAIR_JOBS": "4"} if dual
                                         else {"AXIOM_PR_SDK_PREPARED": "1"})
                    else:
                        self.assertEqual(cap, {})
                    self.write_sdk(role)
                elif role == "core":
                    self.assertEqual(command[1:], ["tools/setup_build_environment.py", "--core"])
                elif role.startswith("inputs-"):
                    self.assertEqual(command[1:], ["-m", "tools.ci.mac_schedule", "prepare",
                                                   role.split("-")[1], *roles[:2]])
                else:
                    self.assertIn(role, ("headless", "browser"))
                    limit = "3" if host == self.large else "2"
                    self.assertIn("--test-concurrency=" + (limit if role == "headless" else "1"), command)
            return {role: 1.0 for role, _, _ in commands}

        for mask in range(1, 8):
            roles = [name for i, name in enumerate(pr_mac.TARGETS) if mask & (1 << i)]
            for headless in ([False, True] if "native" in roles else [False]):
                for mode, host in product(schedule.MODES, (self.large, self.standard)):
                    overlaps, waves = [], []
                    paired = mode in ("auto", "dual-sdk") and len(roles) >= (3 if headless else 2)
                    dual = mode == "dual-sdk" and host == self.large
                    env = dict(self.inputs(roles, headless), MAC_EXECUTION=mode)
                    with self.subTest(roles=roles, headless=headless, mode=mode, host=host), workspace(), \
                            patch.object(schedule, "resources", return_value=host), \
                            patch.object(schedule.targets, "identity", return_value=self.source), \
                            patch.object(schedule, "installed", return_value={}), \
                            patch.object(schedule, "counts", return_value={"test": 1}), \
                            patch.object(schedule, "supervise", side_effect=launch):
                        if "native" in roles:
                            schedule.desktop(env)
                            if Path("outputs").exists():
                                env["DESKTOP_PAIR"] = Path("outputs").read_text().strip().split("=")[1]
                        if env["EARLY_DEVICE"] == "success":
                            schedule.prebuild(env)
                        if headless or set(roles) & schedule.IOS.keys():
                            schedule.run(env)
                            _, completed = schedule.verify_schedule(env)
                            expected = set(roles) - {"native"}
                            self.assertEqual(completed, expected | ({"headless", "browser"} if headless else set()))
                            summary = Path("summary").read_text()
                            self.assertEqual("Node concurrency" in summary, headless)
                            if paired and len(roles) == 2:
                                self.assertNotIn("iOS jobs", summary)
                                self.assertNotIn([], waves)
                            if paired:
                                self.assertIn("4+4" if dual else "6 sequential", summary)
                        self.assertEqual(sorted(p.name for p in schedule.OUT.glob("ci-native-install-*")),
                                         sorted("ci-native-install-" + pr_mac.TARGETS[r] for r in roles))
                        expected = []
                        if paired:
                            if dual:
                                expected.extend([["core", "inputs-both"], roles[:2]])
                            else:
                                expected.extend([["core", "inputs-first"], [roles[0], "inputs-next"]])
                                self.assertEqual(waves[:3], [*expected, [roles[1]]])
                        if headless and len(roles) > 1 and mode != "serial":
                            expected.append([roles[-1], "headless"])
                        self.assertEqual(overlaps, expected)

    def test_diagnostics_never_retry_a_started_sdk_or_produce_a_join(self):
        env = self.inputs(["native", "device", "simulator"], True)
        for failed in (False, True):
            with workspace(), patch.object(schedule.targets, "identity", return_value=self.source):
                with (self.assertRaises(subprocess.CalledProcessError) if failed else nullcontext()):
                    schedule.supervise([[child("device", "raise SystemExit(1)" if failed else "pass")]], False)
                with patch.object(schedule, "sdk_command", side_effect=lambda role, _: child(role, "pass")) as command:
                    schedule.diagnostic("device", env)
                    command.assert_not_called()
                    schedule.diagnostic("simulator", env)
                    schedule.diagnostic("simulator", env)
                    command.assert_called_once_with("simulator", {})
                    with self.assertRaises(ValueError):
                        schedule.diagnostic("device", self.inputs(["native", "simulator"], True))
                self.assertFalse(schedule.REPORT.exists())
                self.assertFalse(Path("outputs").exists())
                with self.assertRaisesRegex(ValueError, "Empty Mac schedule"):
                    schedule.supervise([[], []], False)

    def test_stale_wrong_missing_and_unselected_pairs(self):
        with workspace(), patch.object(schedule.targets, "identity", return_value=self.source):
            env = self.inputs(list(pr_mac.TARGETS), True)
            self.write_sdk("native")
            self.write_sdk("device")
            value = schedule.pair_proof("device", env)
            env["DESKTOP_PAIR"] = value
            schedule.prebuild(env)
            for change in (dict(DESKTOP_PAIR=""), dict(DESKTOP_PAIR="0" * 64),
                           dict(MAC_EXECUTION="serial"), dict(GITHUB_RUN_ID="13"),
                           dict(GITHUB_RUN_ATTEMPT="3"), dict(GITHUB_SHA="c" * 40)):
                with self.assertRaises(ValueError):
                    schedule.prebuild({**env, **change})
            with self.assertRaises(ValueError):
                schedule.plan(dict(self.inputs(["native", "simulator"], True), DESKTOP_PAIR=value))
            with self.assertRaises(ValueError):
                schedule.desktop(self.inputs(["device"]))
            with self.assertRaises(ValueError):
                schedule.prebuild(self.inputs(["native", "device"]))
            with patch.object(schedule.targets, "identity", return_value={**self.source, "tree": "c" * 40}):
                with self.assertRaises(ValueError):
                    schedule.prebuild(env)
            for role in ("native", "device"):
                target = pr_mac.TARGETS[role]
                file = schedule.OUT / f"ci-native-evidence-{target}.json"
                original = file.read_text()
                file.unlink()
                with self.assertRaises(FileNotFoundError):
                    schedule.prebuild(env)
                file.write_text(original + " ")
                with self.assertRaisesRegex(ValueError, "pair receipt"):
                    schedule.prebuild(env)
                file.write_text(original)
                binary = schedule.OUT / ("ci-native-install-" + target) / "binary"
                binary.unlink()
                with self.assertRaisesRegex(ValueError, "native evidence"):
                    schedule.prebuild(env)
                binary.write_text(target)

    def test_shared_inputs_precede_offline_fresh_graphs(self):
        with patch.object(schedule.subprocess, "run") as setup, \
                patch("tools.release.build_native_sdk.resolve_skia") as skia:
            for roles in [["native"], ["native", "native"], ["native", "adapter"], list(pr_mac.TARGETS)]:
                with self.assertRaises(ValueError):
                    schedule.prepare(roles, "both")
            with self.assertRaises(ValueError):
                schedule.prepare(["native", "device"], "unknown")
            setup.assert_not_called()
            skia.assert_not_called()
            for parts in (["both"], ["first", "next"]):
                for part in parts:
                    schedule.prepare(["native", "device"], part)
                commands = [call.args[0] for call in setup.call_args_list]
                self.assertEqual([cmd[cmd.index("--target") + 1] for cmd in commands],
                                 ["macos-arm64", "ios-arm64"])
                self.assertTrue(all("--semantic" in cmd and "--core" not in cmd for cmd in commands))
                self.assertEqual([call.args[0] for call in skia.call_args_list],
                                 ["macos-arm64-metal", "ios-arm64-metal"])
                setup.reset_mock()
                skia.reset_mock()
        with workspace(), patch.object(schedule.subprocess, "check_output", return_value=self.source["merge"]), \
                patch.object(pr_mac.apple_build, "graph", return_value=nullcontext(({}, ""))), \
                patch.object(pr_mac.apple_build, "evidence", return_value={"test": True}), \
                patch.object(verify_native_sdk, "_compile_install") as build:
            env = dict(self.inputs(["native", "device"]), GITHUB_ACTIONS="true", AXIOM_BUILD_NUMBER="0",
                       GITHUB_EVENT_NAME="pull_request", AXIOM_PR_APPLE_BUILD="1", AXIOM_PR_PAIR_JOBS="4")
            staged = dict(env, AXIOM_PR_SDK_PREPARED="1")
            del staged["AXIOM_PR_PAIR_JOBS"]
            for invalid in (dict(env, AXIOM_PR_PAIR_JOBS="6"), dict(staged, AXIOM_PR_SDK_PREPARED="0"),
                            dict(staged, AXIOM_PR_PAIR_JOBS="4")):
                with self.assertRaises(ValueError):
                    verify_native_sdk.verify("ios-arm64", invalid, Path.cwd())
            schedule.OUT.mkdir()
            reviewed = dict(env, GITHUB_EVENT_NAME="workflow_dispatch",
                            GITHUB_WORKFLOW_REF="Mostorm-Labs/axiom/.github/workflows/pr-apple-local.yml@refs/heads/main",
                            RUNNER_NAME="mac-ci-arm64-02", MERGE=self.source["merge"], BUNDLE_IDENTITY="test")
            del reviewed["AXIOM_PR_PAIR_JOBS"]
            verify_native_sdk.verify("ios-arm64", reviewed, Path.cwd())
            self.assertFalse(build.call_args.kwargs["offline"])
            build.reset_mock()
            for flag in (dict(AXIOM_PR_PAIR_JOBS="4"), dict(AXIOM_PR_SDK_PREPARED="1")):
                with self.assertRaises(ValueError):
                    verify_native_sdk.verify("ios-arm64", {**reviewed, **flag}, Path.cwd())
            for valid in (env, staged):
                for bad in (dict(AXIOM_PR_IOS_JOBS="2"), dict(AXIOM_NATIVE_PARALLEL="12"),
                            dict(AXIOM_PR_APPLE_BUILD="0"), dict(GITHUB_EVENT_NAME="push")):
                    with self.assertRaises(ValueError):
                        verify_native_sdk.verify("ios-arm64", {**valid, **bad}, Path.cwd())
                build.assert_not_called()
                verify_native_sdk.verify("ios-arm64", valid, Path.cwd())
                self.assertTrue(build.call_args.kwargs["offline"])
                build.reset_mock()

    def test_workflow_default_keeps_one_sdk_at_both_budgets(self):
        workflow = Path(__file__).resolve().parents[2] / ".github/workflows/pr-mac.yml"
        mode, = [line.split(":", 1)[1].strip() for line in workflow.read_text().splitlines()
                 if line.strip().startswith("MAC_EXECUTION:")]
        self.assertEqual(mode, "single-sdk")
        for host in ((3, 7_000_000_000 / 1024**3, 1), self.large):
            self.assertEqual(schedule.sdk_policy(*host, mode), "single")
            self.assertEqual(schedule.budget(*host[:2], mode), schedule.budget(*host[:2], "auto"))

    def test_resource_fallback_and_failed_wave_never_acknowledged(self):
        env = self.inputs(["native", "device"])
        limit = 7_000_000_000 / 1024**3
        self.assertEqual(schedule.sdk_policy(3, limit, 1, "auto"), "staged")
        self.assertEqual(schedule.sdk_policy(*self.large, "auto"), "staged")
        self.assertEqual(schedule.sdk_policy(9, 16, 1, "dual-sdk"), "staged")
        self.assertEqual(schedule.sdk_policy(10, 15, 1, "dual-sdk"), "staged")
        self.assertEqual(schedule.sdk_policy(*self.large, "dual-sdk"), "dual")
        for small, host in product(((2, 16, 1), (3, limit - .01, 1), (10, 16, 2),
                                    (10, 16, 4), (10, 16, 0)), (self.standard, self.large)):
            env["MAC_EXECUTION"] = "auto" if host == self.standard else "dual-sdk"
            stage = "inputs-first" if host == self.standard else "inputs-both"
            with patch.object(schedule, "resources", side_effect=[small, host, small]), \
                    patch.object(schedule, "supervise", return_value={"core": 1, stage: 1}) as run:
                self.assertFalse(schedule.pair(["native", "device"], env))
                run.assert_not_called()
                self.assertFalse(schedule.pair(["native", "device"], env))
                self.assertEqual(run.call_count, 1)
                self.assertEqual(run.call_args.args[0][0][0][0], "core")
        for host, before in ((self.large, [{"core": 1, "inputs-both": 1}]),
                             (self.standard, []), (self.standard, [{"core": 1, "inputs-first": 1}]),
                             (self.standard, [{"core": 1, "inputs-first": 1}, {"native": 1, "inputs-next": 1}])):
            env["MAC_EXECUTION"] = "auto" if host == self.standard else "dual-sdk"
            for failure in (TimeoutError(), InterruptedError(), subprocess.CalledProcessError(7, "ninja"), {}):
                with workspace(), patch.object(schedule.targets, "identity", return_value=self.source), \
                        patch.object(schedule, "resources", return_value=host), \
                        patch.object(schedule, "supervise", side_effect=[*before, failure]) as run:
                    with self.assertRaises(type(failure) if failure else ValueError):
                        schedule.desktop(env)
                    self.assertEqual(run.call_count, len(before) + 1)
                    self.assertFalse(Path("outputs").exists())
                    self.assertFalse(schedule.REPORT.exists())

    def test_measurements_are_specific_to_compiler_work_and_our_descendants(self):
        with workspace():
            directory = schedule.OUT / "ci-native-build-macos-arm64"
            directory.mkdir(parents=True)
            (directory / ".ninja_log").write_text(
                "# ninja log v5\n0\t9\t0\tcopy.hpp\t0\n0\t3\t0\ta.pch\t0\n1\t4\t0\tb.o\t0\n"
                "3\t4\t0\tc.o\t0\n4\t5\t0\td.a\t0\n5\t6\t0\tsdk/axiom.framework/axiom\t0\n")
            self.assertEqual(schedule.compiler_peak("native"), 2)
            rows = "3 2 2048\n2 1 1024\n4 2 4096\n5 1 8192\n"
            with patch.object(schedule.subprocess, "check_output", return_value=rows):
                self.assertEqual(schedule.sample_memory([SimpleNamespace(pid=2)]), 7)


class Proofs(unittest.TestCase):
    def test_install_is_bound_to_verified_bytes(self):
        with workspace():
            native = schedule.NATIVE / "lib/axiom.framework/axiom"
            native.parent.mkdir(parents=True)
            native.write_bytes(b"consumer")
            schedule.ARCHIVE.parent.mkdir()
            schedule.WEB.mkdir(parents=True)
            schedule.SAMPLE.parent.mkdir(parents=True)
            schedule.SAMPLE.write_text("sample")
            wasm = schedule.WEB / "axiom.wasm"
            wasm.write_bytes(b"installed")
            source = dict(merge="1" * 40, tree="2" * 40, attempt=2, run="17")
            manifest = json.dumps(dict(source_revision=source["merge"], kind="js-sdk",
                                       files={"axiom.wasm": schedule.digest(wasm)}))
            (schedule.WEB / "manifest.json").write_text(manifest)
            with zipfile.ZipFile(schedule.ARCHIVE, "w") as archive:
                archive.writestr("manifest.json", manifest)
            receipt = web_receipt.receipt(schedule.ARCHIVE, "17", source["merge"], 1)
            env = dict(NATIVE_PROOF="17:" + source["merge"] + ":2", NATIVE_SEAL=schedule.seal(schedule.NATIVE),
                       WEB_RECEIPT=receipt)
            self.assertEqual(schedule.installed(env, source)["web"], receipt)
            for key in env:
                with self.assertRaises(ValueError):
                    schedule.installed({**env, key: "old"}, source)
            for path in (wasm, native, schedule.ARCHIVE, schedule.WEB / "manifest.json"):
                previous = path.read_bytes()
                path.write_bytes(b"other")
                with self.assertRaises(ValueError):
                    schedule.installed(env, source)
                path.unlink()
                with self.assertRaises((ValueError, FileNotFoundError)):
                    schedule.installed(env, source)
                path.write_bytes(previous)
            # Reconstruct the final workflow environment from the earlier
            # consumer step. A changed input after a passing suite must fail.
            steps = {"early_device": {"outcome": "skipped"},
                     "consumer": {"outputs": {"proof": env["NATIVE_PROOF"], "seal": env["NATIVE_SEAL"]}}}
            final = dict(WEB_RECEIPT=receipt, PR_TARGETS='["w5-browser","w5-controller"]',
                         APPLE_TARGETS='["macos-arm64"]', SELECTION='["headless","web"]', SIMULATOR="false")
            for role, file, n in (("headless", suites.SUITES["w5-controller"][0], 3),
                                  ("browser", schedule.BROWSER, 1)):
                (schedule.OUT / (role + ".counts")).write_text(json.dumps({file: n}))
                (schedule.OUT / (role + ".tap")).write_text(
                    f"# pass {n}\n# fail 0\n# skipped 0\n# cancelled 0\n# todo 0\n")
            with patch.object(schedule.targets, "identity", return_value=source):
                plan = schedule.plan(dict(env, **final, EARLY_DEVICE="skipped"))
                schedule.REPORT.write_text(json.dumps(dict(plan=plan, results=schedule.evidence(plan))))
                selected = {"schedule", "tests"}
                pr_mac.recheck_schedule(steps, selected, final)
                native.write_bytes(b"changed after the tests")
                with self.assertRaisesRegex(ValueError, "Signed consumer"):
                    pr_mac.recheck_schedule(steps, selected, final)
                native.write_bytes(b"consumer")
                (schedule.OUT / "browser.counts").unlink()
                with self.assertRaises(FileNotFoundError):
                    pr_mac.recheck_schedule(steps, selected, final)

    def test_suite_minimums_require_each_selected_file(self):
        with workspace():
            schedule.OUT.mkdir()
            paths = schedule.suites(suites.ALL)
            self.assertEqual(sum(paths.values()), 21)
            tap = schedule.OUT / "headless.tap"
            tap.write_text("# pass 21\n# fail 0\n# skipped 0\n# cancelled 0\n# todo 0\n")
            data = schedule.OUT / "headless.counts"
            data.write_text(json.dumps(paths))
            self.assertEqual(schedule.counts("headless", paths), paths)
            left, right = list(paths)[:2]
            for bad in (dict(paths, unexpected=1), {**paths, left: 0, right: paths[right] + paths[left]},
                        {name: n for name, n in paths.items() if name != left}):
                data.write_text(json.dumps(bad))
                with self.assertRaises(ValueError):
                    schedule.counts("headless", paths)
            with self.assertRaises(FileNotFoundError):
                schedule.counts("browser", {schedule.BROWSER: 1})

    def test_only_prebuild_while_web_is_pending_with_two_slices(self):
        for roles in ([], ["device"], ["simulator"], list(schedule.IOS)):
            for paths in ([], list(suites.ALL)):
                early = bool(paths) and len(roles) == 2
                for outcome in ("skipped", "success", "cancelled", "failure", ""):
                    if outcome == ("success" if early else "skipped"):
                        self.assertEqual(schedule.pending(roles, paths, outcome), ["simulator"] if early else roles)
                    else:
                        with self.assertRaises(ValueError):
                            schedule.pending(roles, paths, outcome)

    def test_exact_schedule_receipt_and_failure_before_publication(self):
        with workspace():
            plan = dict(source=dict(run="1", merge="a" * 40, tree="b" * 40, attempt=1),
                        devices=["device"], suites=[], inputs={})
            file = schedule.OUT / "ci-native-evidence-ios-arm64.json"
            env = dict(EARLY_DEVICE="skipped", MAC_EXECUTION="serial", GITHUB_STEP_SUMMARY="summary")
            proof = dict(target="ios-arm64", source_revision="a" * 40, tree="b" * 40,
                         run_id="1", run_attempt="1")
            with patch.object(schedule, "plan", return_value=plan), \
                    patch.object(schedule.subprocess, "check_output", return_value=b"10000000000"):
                with patch.object(schedule, "supervise", side_effect=TimeoutError), self.assertRaises(TimeoutError):
                    schedule.run(env)
                self.assertFalse(schedule.REPORT.exists())
                file.write_text(json.dumps(proof))
                with patch.object(schedule, "supervise", return_value={"device": .1}):
                    schedule.run(env)
                self.assertEqual(schedule.verify("device", env), [])
                steps = {"early_device": {"outcome": "skipped"}}
                pr_mac.recheck_schedule(steps, {"schedule", "device"}, env)
                with self.assertRaisesRegex(ValueError, "Unexpected scheduled Mac results"):
                    pr_mac.recheck_schedule(steps, {"schedule", "simulator"}, env)
                with self.assertRaises(ValueError):
                    schedule.verify("simulator", env)
                with self.assertRaises(ValueError):
                    schedule.run(env)
                for key in proof:
                    file.write_text(json.dumps({**proof, key: "old"}))
                    with self.assertRaises(ValueError):
                        schedule.verify("device", env)
                file.write_text(json.dumps({**proof, "files": {"replacement": "changed"}}))
                with self.assertRaisesRegex(ValueError, "Wrong Mac schedule receipt"):
                    pr_mac.recheck_schedule(steps, {"schedule", "device"}, env)
