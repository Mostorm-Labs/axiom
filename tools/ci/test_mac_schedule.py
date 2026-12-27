"""Small real process groups and deliberately incompatible local receipts."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch
import zipfile

from tools.ci import mac_consumers as suites, mac_schedule as schedule, pr_mac, web_receipt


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
                f"p=subprocess.Popen([sys.executable,'-c',{sleeper!r}]); "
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
