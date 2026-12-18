"""Exercise the real collector with scripted device copies and a monotonic clock."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import board_driver as driver


RUN = "123456789abcdef0"
UDID = "00008101-0000000000000001"
START = b'{"kind":"start","run":"123456789abcdef0","t":0}\n'
OP = b'{"kind":"op","index":1,"t":100}\n'
FINISH = b'{"kind":"finish","t":10000}\n'


class AppleCollectionTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.events = self.root / "events.jsonl"
        self.now = 0

    def collect(self, copies, usb=(), device=UDID, enabled=True):
        primary, wired = iter(copies), iter(usb)

        def command(args, timeout):
            if "launch" in args:
                return b""
            if args[0] == "xcrun":
                if (args[args.index("--device")+1] != device or
                        args[args.index("--source")+1] != "Documents/123456789abcdef0.jsonl"):
                    raise AssertionError("unexpected device or run")
                path = Path(args[args.index("--destination")+1])
                data = next(primary, RuntimeError("copy unavailable"))
            else:
                # Only serve the exact USB device, sandbox and document requested.
                if (args[0] != "/local/ios-deploy" or "--no-wifi" not in args or
                        args[args.index("--id")+1] != UDID or
                        args[args.index("--bundle_id")+1] != "dev.mostorm.axiom.boardsoak" or
                        "--download=/Documents/123456789abcdef0.jsonl" not in args):
                    raise AssertionError("unexpected USB request")
                path = Path(args[args.index("--to")+1]) / "Documents" / (RUN+".jsonl")
                path.parent.mkdir()
                data = next(wired, RuntimeError("USB unavailable"))
            if isinstance(data, Exception):
                self.now += min(12, timeout)
                raise data
            path.write_bytes(data)
            return b""

        def sleep(seconds):
            self.now += seconds

        with patch.dict(os.environ, {"AXIOM_IOS_DEPLOY": "/local/ios-deploy" if enabled else ""}), \
             patch.object(driver, "command", command), patch.object(driver, "time") as clock:
            clock.monotonic.side_effect = lambda: self.now
            clock.sleep.side_effect = sleep
            host = driver.AppleBoard({"device": device}, self.root, RUN)
            driver.collect_device(host, RUN+":10:100:default:grouped", 10, self.events, threading.Event())

    def test_device_timeout_then_usb_recovers_only_complete_new_records(self):
        self.collect([START + OP[:5], RuntimeError("Command timeout"), subprocess.TimeoutExpired("xcrun", 22)],
                     [START + OP + FINISH[:6], START + OP + FINISH])
        self.assertEqual(self.events.read_bytes(), START + OP + FINISH)
        log = (self.root/"collection.jsonl").read_text()
        self.assertIn("Command timeout", log)
        self.assertIn("ios-deploy", log)

    def test_transient_primary_failure_does_not_duplicate_tail_or_require_usb(self):
        self.collect([START, RuntimeError("Command timeout"), START + OP + FINISH], enabled=False)
        self.assertEqual(self.events.read_bytes(), START + OP + FINISH)

    def test_replaced_or_truncated_snapshot_is_fatal_before_append(self):
        for new in (START, START+OP.replace(b'"index":1', b'"index":2')+FINISH,
                    START.replace(b'123456', b'234567')+OP+FINISH):
            with self.subTest(new=new), self.assertRaises(ValueError):
                self.collect([START+OP, new, START+OP+FINISH])
            self.assertEqual(self.events.read_bytes(), START+OP)
            self.events.unlink()

    def test_foreign_run_on_first_usb_read_is_rejected(self):
        with self.assertRaises(ValueError):
            self.collect([RuntimeError("timeout")], [START.replace(b'123456', b'234567')+FINISH])
        self.assertEqual(self.events.read_bytes(), b"")

    def test_repeated_start_cannot_continue_a_previous_run(self):
        with self.assertRaises(ValueError):
            self.collect([START+OP, START+OP+START+FINISH])
        self.assertEqual(self.events.read_bytes(), START+OP)

    def test_both_transports_permanently_failed_leave_only_verified_bytes(self):
        with self.assertRaisesRegex(TimeoutError, "collection failed"):
            self.collect([START+OP])
        log = (self.root/"collection.jsonl").read_text()
        self.assertIn("copy unavailable", log)
        self.assertIn("USB unavailable", log)
        self.assertEqual(self.events.read_bytes(), START+OP)
        self.assertEqual(self.now, 70)

    def test_samples_after_recovery_do_not_reset_progress_or_blame_old_error(self):
        sample = b'{"kind":"sample","t":105}\n'
        with self.assertRaisesRegex(TimeoutError, "probe stopped responding"):
            self.collect([START+OP, RuntimeError("old timeout")]+[START+OP+sample*i for i in range(1,16)]
                         +[START+OP+sample*15+FINISH], enabled=False)
        self.assertNotIn(FINISH, self.events.read_bytes())

    def test_late_finish_cannot_rescue_a_stopped_probe(self):
        # Last progress at zero, then snapshot reads every 6s. A timeout
        # starting at 66s cannot open a new USB budget after 70s.
        with self.assertRaises(TimeoutError):
            self.collect([START+OP]*11 + [RuntimeError("timeout")], [START+OP+FINISH])
        self.assertEqual(self.events.read_bytes(), START+OP)
        self.assertEqual(self.now, 70)

    def test_usb_cannot_overwrite_a_verified_primary_prefix(self):
        with self.assertRaises(ValueError):
            self.collect([START+OP, RuntimeError("timeout")], [START+FINISH])
        self.assertEqual(self.events.read_bytes(), START+OP)

    def test_device_failure_from_usb_is_preserved(self):
        failure = b'{"kind":"error","message":"render stalled","t":150}\n'
        self.collect([START, RuntimeError("timeout")], [START+failure])
        self.assertEqual(self.events.read_bytes(), START+failure)

    def test_device_name_never_falls_back_to_an_arbitrary_usb_target(self):
        with self.assertRaisesRegex(TimeoutError, "copy unavailable"):
            self.collect([], [START+OP+FINISH], device="Tablet")
        self.assertEqual(self.events.read_bytes(), b"")
