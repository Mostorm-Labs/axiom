import argparse
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import report
import run


class EvidenceTests(unittest.TestCase):
    def setUp(self):
        self.info = dict(run="001", utc="time", mode="s65", seconds=10, profile="continuous",
                         phases=["continuous"], input="view")
        sample = dict(kind="sample", memoryKB=2048, cpuMs=250, threads=4, handles=20, status="ready")
        self.events = [
            dict(kind="start", t=0, device="S65", product="S65", sdk="1.0", seconds=10, status="ready", mode="s65", pixelPairs=True),
            dict(sample, t=10),
            dict(kind="phase", t=12, name="continuous"),
            dict(kind="pixel", t=100, index=1, expectedAlpha=255, alpha=255, expectedWidth=10, width=9, released=False),
            dict(kind="pixel", t=200, index=1, expectedAlpha=0, alpha=0, expectedWidth=0, width=0, released=True),
            dict(kind="op", t=210, phase="continuous", action="line", index=1, preview="seen",
                 strokes=1, commitMs=2, presentMs=44, status="ready"),
            dict(sample, t=5010),
            dict(sample, t=10010),
            dict(kind="finish", t=10012, operations=1)
        ]

    def result(self):
        return report.summarize(self.info, map(json.dumps, self.events))[0]

    def test_good_and_replay(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            (directory/"run.json").write_text(json.dumps(self.info))
            (directory/"events.jsonl").write_text("\n".join(map(json.dumps, self.events)))
            result = report.write_report(directory)
            self.assertEqual(result["verdict"], "PASS")
            self.assertEqual(result["presentP95Ms"], 44)
            self.assertTrue((directory/"report.html").exists())
            self.assertTrue((directory/"summary.json").exists())

    def test_non_ready_missing_stroke_timing_and_stale_overlay(self):
        for i, key, value in [(0,"status","unsupported"),(3,"width",14),(4,"alpha",11),(5,"preview","absent"),
                              (5,"index",2),(5,"status","unavailable"),(5,"strokes",0),(5,"presentMs",3500),
                              (7,"memoryKB",None),(8,"t",9990),(8,"operations",0)]:
            with self.subTest(key=key):
                old = self.events[i][key]
                self.events[i][key] = value
                self.assertEqual(self.result()["verdict"], "FAIL")
                self.events[i][key] = old

    def test_ready_alone_does_not_prove_preview(self):
        self.events[5].update(action="circle", preview="unchecked")
        del self.events[3:5]
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_fallback_distinct_from_s65(self):
        self.info["mode"] = "fallback"
        self.events[0]["mode"] = "fallback"
        for row in self.events:
            if "status" in row:
                row["status"] = "unsupported"
        self.events[3].update(expectedAlpha=0, alpha=0, expectedWidth=0, width=0)
        self.events[5]["preview"] = "absent"
        self.assertEqual(self.result()["verdict"], "PASS")
        self.info["mode"] = "s65"
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_no_success_for_stalled_or_partial_probe(self):
        self.events.pop()
        self.assertEqual(self.result()["verdict"], "FAIL")
        for raw in [[], [b'{"kind":'], [b'{"kind":"finish"}']]:
            report_result = report.summarize(self.info, raw)[0]
            self.assertEqual(report_result["verdict"], "FAIL")

    def test_missing_retirement_sample(self):
        del self.events[4]
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_recovery_threshold(self):
        self.events[6:6] = [dict(kind="waiting", phase="continuous", status="unavailable", t=250),
                            dict(kind="recovery", phase="continuous", t=2251, ms=2001)]
        self.assertEqual(self.result()["verdict"], "FAIL")
        self.events[7].update(t=2250, ms=2000)
        self.assertEqual(self.result()["verdict"], "PASS")
        self.assertTrue(self.result()["warnings"])
        del self.events[7]
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_lifecycle_target(self):
        self.info["minCycles"] = 1
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_windows_requires_width_evidence(self):
        self.info.update(mode="windows", input="both")
        self.events[0].update(mode="windows", pixelPairs=False)
        self.events[5].update(action="style", input="pen")
        del self.events[3:5]
        self.assertEqual(self.result()["verdict"], "FAIL")
        self.events.insert(3, dict(kind="width", t=110, index=1, expectedWidth=12, width=11))
        self.assertEqual(self.result()["verdict"], "PASS")
        self.assertEqual(self.result()["accelerationRate"], 1)

    def test_kit_revision_mismatch(self):
        self.events[0].update(revision="old")
        self.info["kit"] = {"sdk":"1.0","revision":"new"}
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_unmatched_lifecycle(self):
        self.events.insert(6, dict(kind="lifecycle", t=218, action="reattach", status="ready"))
        self.assertEqual(self.result()["verdict"], "FAIL")

    def test_resource_review_skips_warmup_and_other_phases(self):
        series = [dict(phase="curve", t=600000*cycle+5000*i, memoryKB=level)
                  for cycle, level in enumerate([50,20,30,40,50]) for i in range(8)]
        self.assertEqual(report.comparable_growth(series, "memoryKB"), (20,50))
        for item in series[-8:]:
            item["phase"] = "short"
        self.assertIsNone(report.comparable_growth(series, "memoryKB"))

    def test_escape_html_and_early_error(self):
        self.info["failure"] = "<script>"
        result, samples = report.summarize(self.info, [])
        html = report.render(result, samples)
        self.assertIn("&lt;script&gt;", html)
        self.assertNotIn("<script>", html)


class BackgroundEvidenceTests(unittest.TestCase):
    def test_steady_window_excludes_warmup_and_boundary_crossing(self):
        mode = "plain"
        enter = {"kind": "phase", "phase": mode, "steadyAfter": 10, "steadyUntil": 100}
        proof = {"kind": "paper", "phase": mode, "background": {"mode": mode}, "documentId": "board"}
        leave = {"kind": "paperEnd", "phase": mode, "t": 102}
        stroke = {"kind": "op", "phase": mode, "action": "line", "strokes": 1, "input": "pen",
                  "commitMs": 5, "presentMs": 30}
        motion = {"kind": "op", "phase": mode, "action": "paperNavigation", "strokes": 0,
                  "beginMs": 55, "t": 90, "gestureMs": 35, "updateMs": [2, 55, 101]}
        rows = [{"kind": "display"}, proof, enter, dict(stroke, beginMs=4, t=15, presentMs=250),
                dict(stroke, beginMs=22, t=30), dict(stroke, input="touch", beginMs=39, t=50),
                motion, dict(stroke, beginMs=99, t=101, presentMs=400), leave]
        result = report.summarize_background(rows, {"phases": [mode], "input": "both"},
                                             lambda ok, message: self.assertTrue(ok, message))
        stats = result["backgroundModes"][mode]
        self.assertEqual((stats["operations"], stats["excluded"]), (3, 2))
        self.assertEqual(stats["presentMs"]["max"], 30)
        self.assertEqual(stats["navigationUpdatesOver50Ms"], 2)
        self.assertEqual(stats["navigationUpdatesOver100Ms"], 1)

    def test_incomplete_background_records_produce_failure(self):
        info = {"mode": "windows", "run": "1", "utc": "test", "profile": "background",
                "phases": ["plain"], "input": "pen", "seconds": 30}
        records = [{"kind": "display", "t": 2}, {"kind": "phase", "phase": "plain", "t": 4,
                    "name": "plain", "steadyAfter": 5, "steadyUntil": 30},
                   {"kind": "paper", "phase": "plain", "t": 5, "background": {"mode": "plain"}}]
        result, _ = report.summarize(info, map(json.dumps, records))
        self.assertEqual(result["verdict"], "FAIL")
        self.assertIn("背景对照记录不完整或格式无效", result["failures"])


class DriverTests(unittest.TestCase):
    def test_duration(self):
        for text, expected in [("10m",600),("2h",7200),("8h",28800),("24h",86400)]:
            self.assertEqual(run.duration(text), expected)
        for text in ("2", "-1h", "1.5h", "9s", "25h"):
            with self.assertRaises(argparse.ArgumentTypeError):
                run.duration(text)

    def test_damaged_kit_is_rejected_before_install(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root/"android").mkdir()
            (root/"android/AxiomInkSoak.apk").write_bytes(b"bad")
            (root/"manifest.json").write_text(json.dumps(dict(kind="ink-soak-android",
                files={"android/AxiomInkSoak.apk":"different"})))
            (root/"build-info.json").write_text(json.dumps(dict(platform="android")))
            with self.assertRaisesRegex(RuntimeError, "hash"):
                run.verify_kit(root,"android")

    @patch.object(run, "execute")
    def test_choose_unique_s65(self, command):
        devices = b"List of devices attached\nONE\tdevice\nTWO\tdevice\nBAD\toffline\n"
        command.side_effect = [devices, b"S65\n", b"Pixel\n"]
        self.assertEqual(run.serial("adb", "S65"), "ONE")
        self.assertEqual(command.call_args.args[-1], "ro.product.name")
        command.side_effect = [devices, b"S65\n", b"S65\n"]
        with self.assertRaises(RuntimeError):
            run.serial("adb", "S65")

    def test_heartbeat_cannot_mask_stall(self):
        class Stalled:
            def read(self):
                return b'{"kind":"sample","t":22000,"phase":"circle"}\n'
        with patch.object(run.time, "monotonic", side_effect=[0,36]):
            with self.assertRaises(TimeoutError):
                run.collect(Stalled(), io.BytesIO(), 600)


if __name__ == "__main__":
    unittest.main()
