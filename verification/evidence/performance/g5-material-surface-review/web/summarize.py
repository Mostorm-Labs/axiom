"""Reduce a raw.json.gz measurement using nearest-rank percentiles."""
import argparse
import gzip
import json
import math
from pathlib import Path


def stats(values):
    ordered = sorted(values)

    def percentile(fraction):
        return round(ordered[math.ceil(fraction * len(ordered)) - 1], 2)

    return {
        "count": len(ordered),
        "p50_ms": percentile(0.5),
        "p95_ms": percentile(0.95),
        "max_ms": percentile(1),
    }


def duration(call):
    return call["end"] - call["begin"]


def reduce_case(row, moves_per_stroke):
    move_times, next_frame_times, active_frame_times, move_roundtrips = [], [], [], []
    up_times, up_frame_times, up_roundtrips, active_counts = [], [], [], []
    assert len(row["strokes"]) == 3 and not row["errors"]
    for index, stroke in enumerate(row["strokes"], start=1):
        assert stroke["objects"] == index
        assert stroke["generation"] == stroke["presentedGeneration"]
        calls = stroke["calls"]
        pointers = [(i, c) for i, c in enumerate(calls) if c["command"] == "pointer"]
        assert [c["phase"] for _, c in pointers] == [0] + [1] * moves_per_stroke + [2]
        down_index, up_index = pointers[0][0], pointers[-1][0]
        for move_index, move in pointers[1:-1]:
            frame = calls[move_index + 1]
            assert frame["command"] == "frame"
            move_times.append(duration(move))
            next_frame_times.append(duration(frame))
        active = [c for c in calls[down_index + 1:up_index] if c["command"] == "frame"]
        active_counts.append(len(active))
        active_frame_times.extend(duration(frame) for frame in active)
        up_times.append(round(duration(calls[up_index]), 2))
        post_up = next(c for c in calls[up_index + 1:] if c["command"] == "frame")
        up_frame_times.append(round(duration(post_up), 2))
        assert len(stroke["samples"]) == moves_per_stroke
        move_roundtrips.extend(stroke["samples"])
        up_roundtrips.append(round(stroke["upTwoRafMs"], 2))

    return {
        "brush": row["brush"],
        "dpr": row["dpr"],
        "presetRevision": row["info"]["preset"]["revision"],
        "gpu": row["info"]["gpu"],
        "canvas": row["info"]["canvas"],
        "firstFrameAfterMoveWasm": stats(next_frame_times),
        "moveWasm": stats(move_times),
        "activeFrameWasm": stats(active_frame_times),
        "firstFrameAfterUpWasmMs": up_frame_times,
        "upWasmMs": up_times,
        "movePlusTwoRaf": stats(move_roundtrips),
        "upPlusTwoRafMs": up_roundtrips,
        "activeFrameCallCounts": active_counts,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("raw", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    with gzip.open(args.raw, "rt") as file:
        raw = json.load(file)
    cases = {(r["dpr"], r["brush"]) for r in raw["runs"]}
    assert len(raw["runs"]) == 6 and cases == {
        (dpr, brush) for dpr in (2, 4) for brush in ("round", "chalk", "crayon")
    }
    rows = [reduce_case(row, raw["input"]["moves"]) for row in raw["runs"]]
    summary = {
        "revision": raw["head"], "browser": raw["browser"], "input": raw["input"],
        "rows": sorted(rows, key=lambda r: (r["dpr"], r["brush"])),
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(summary, indent=2) + "\n")


if __name__ == "__main__":
    main()
