"""Verify that the observations and summary belong to the intended production Web build."""
import gzip
import json
import subprocess
import sys
import tempfile
from pathlib import Path


SUITE = Path(__file__).resolve().parent
REVISION = "39259d71d20b1048e0e4d86ccda1aa2a4b350abf"


def check_identity(build):
    assert build["sourceRevision"] == REVISION and build["dirty"] is False
    assert build["sdkVersion"] == "1.0.0.0" and build["platform"] == "web"


def main():
    captured = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else SUITE
    with gzip.open(captured / "raw.json.gz", "rt") as file:
        raw = json.load(file)
    assert raw["head"] == REVISION
    for row in raw["runs"]:
        check_identity(row["info"]["build"])
        assert row["info"]["canvas"] == [1000 * row["dpr"], 650 * row["dpr"]]
    with tempfile.TemporaryDirectory() as scratch:
        generated = Path(scratch) / "summary.json"
        subprocess.run(
            [sys.executable, SUITE.parents[1] / "web/summarize.py", captured / "raw.json.gz", generated],
            check=True,
        )
        assert (captured / "summary.json").read_bytes() == generated.read_bytes()
    callbacks = json.loads((captured / "demo-callbacks.json").read_text())
    check_identity(callbacks["setup"]["build"])
    assert not callbacks["errors"] and len(callbacks["strokes"]) == 3
    switches = json.loads((captured / "brush-switch.json").read_text())
    expected_orders = [
        ["round", "chalk", "crayon", "chalk"],
        ["crayon", "chalk", "round", "crayon"],
        ["chalk", "crayon", "round", "chalk"],
    ]
    assert [run["order"] for run in switches["runs"]] == expected_orders
    for run in switches["runs"]:
        check_identity(run["info"]["build"])
        assert not run["errors"] and run["info"]["startObjects"] == 0
        assert [s["brush"] for s in run["strokes"]] == run["order"]
        for index, stroke in enumerate(run["strokes"], start=1):
            assert stroke["objects"] == index and stroke["generation"] == stroke["presented"]
            assert len(stroke["moveFrames"]) == 6
            for move, frame in enumerate(stroke["moveFrames"], start=1):
                assert frame["x"] == 120 + move * 17 and frame["end"] >= frame["begin"]
    print("Verified build identity, six writing cases, three callback trials, three brush orders and summary.")


if __name__ == "__main__":
    main()
