import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from verification.tools import run_android_instrumentation as launcher


class AndroidInstrumentationTest(unittest.TestCase):
    snapshot = dict(format="axiom-android-instrumentation-snapshot-v1", surfaceGeneration=2,
                    deviceGeneration=2, metricsGeneration=4, documentAttached=True,
                    pointerBatchCount=3, nativeWindowToken=123)
    failed = ("INSTRUMENTATION_RESULT: error=java.util.concurrent.ExecutionException: "
              "java.lang.IllegalStateException: Android harness already closed\n"
              "INSTRUMENTATION_RESULT: status=HARNESS_FAILED\nINSTRUMENTATION_CODE: 0\n")

    def output(self, **change):
        return (f"INSTRUMENTATION_RESULT: snapshot={json.dumps(self.snapshot | change)}\n"
                "INSTRUMENTATION_RESULT: status=HARNESS_STARTED\nINSTRUMENTATION_CODE: -1\n")

    def test_single_complete_snapshot(self):
        self.assertEqual(launcher.parse_result(self.output(), 0), self.snapshot)
        for change in (dict(format="other"), dict(surfaceGeneration=1), dict(deviceGeneration=20),
                       dict(metricsGeneration=None), dict(documentAttached=False),
                       dict(pointerBatchCount=30), dict(nativeWindowToken=0)):
            with self.subTest(change=change), self.assertRaises(RuntimeError):
                launcher.parse_result(self.output(**change), 0)
        for log in ("", self.output() * 2, self.output().replace("STARTED", "FAILED"),
                    self.output().replace("CODE: -1", "CODE: 0"), self.output().split("\n", 1)[1]):
            with self.assertRaises(RuntimeError):
                launcher.parse_result(log, 0)
        with self.assertRaises(RuntimeError):
            launcher.parse_result(self.output(), 1)

    def test_failure_keeps_the_original_error_and_never_uses_a_previous_snapshot(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            result = path / "instrumentation-result.json"
            result.write_text(json.dumps(self.snapshot))
            args = ["launcher", "--app-apk", __file__, "--test-apk", __file__, "--output", directory]
            with (patch.object(sys, "argv", args), patch.object(launcher, "choose_serial", return_value="emulator"),
                  patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], 0, self.failed, "")) as adb,
                  self.assertRaisesRegex(RuntimeError, "Android harness already closed")):
                launcher.main()
            self.assertEqual(adb.call_count, 3)  # two installs and just one instrument
            self.assertFalse(result.exists())
            self.assertEqual((path / "instrumentation-log.txt").read_text(), self.failed)
