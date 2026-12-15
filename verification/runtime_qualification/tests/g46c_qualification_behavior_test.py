import json
import pathlib
import subprocess
import sys
import tempfile

if sys.argv[1] == "--artifact":
    data = json.loads(pathlib.Path(sys.argv[2]).read_text())
else:
    runner = pathlib.Path(sys.argv[1]).resolve()
    out = pathlib.Path(tempfile.mkdtemp(prefix="g46c-contract-"))
    proc = subprocess.run([str(runner), str(out), "contract", "--small"], capture_output=True, text=True, timeout=180)
    if proc.returncode != 0:
        raise SystemExit(f"runner failed unexpectedly: {proc.stdout}{proc.stderr}")
    data = json.loads((out / "qualification-run.json").read_text())
    assert data["small_behavior_profile"]
required = {"select-deselect", "move-resize-rotate", "slow-fast-pan-zoom-fit", "handle-hover", "multi-select", "move-snap-guide", "continuous-zoom", "zoom-settle", "zoom-to-fit", "100K-active-ink-laser", "100K-transform-overlay"}
ids = {entry["id"] for entry in data["runs"]}
missing = required - ids
if missing:
    raise AssertionError(f"missing frozen scenario selectors: {sorted(missing)}")
for entry in data["runs"]:
    for key in ("selected_count", "camera_generation_after", "transform_committed", "guide_count", "replay_digest"):
        if key not in entry:
            raise AssertionError(f"{entry['id']} lacks behavior metric {key}")
    assert entry["passed"], entry
    large = entry["id"].startswith("100K-") and not data["small_behavior_profile"]
    assert entry["objects"] == (100000 if large else 3)
    count = entry["objects"] + entry["pen_commit_count"]
    assert entry["semantic_block_objects"] == ([65535, count - 65535] if large else [count])
    assert entry["semantic_digest_format"] == ("g46c-snapshot-v2-blocks-v1" if large else "snapshot-v2")
runs = {entry["id"]: entry for entry in data["runs"]}
assert runs["select-deselect"]["selected_count"] == 0
assert runs["multi-select"]["selected_peak"] == 2
assert runs["handle-hover"]["handle_hits"] == 9
for name in ("move-resize-rotate", "100K-transform-overlay"):
    transform = runs[name]
    assert transform["transform_committed"] == 3
    assert transform["selected_count"] == transform["transient_transform_peak"] == 1
    # Select, zoom, then down/move/up for each transform without a repair frame.
    assert len(transform["frame_ms_samples"]) == 2 + 3 * 3
if data["small_behavior_profile"]:
    assert runs["move-resize-rotate"]["semantic_digest"] == runs["100K-transform-overlay"]["semantic_digest"]
    assert runs["move-resize-rotate"]["semantic_digest"] != runs["select-deselect"]["semantic_digest"]
assert runs["move-snap-guide"]["guide_count"] >= 1
assert runs["continuous-zoom"]["camera_generation_after"] > runs["continuous-zoom"]["camera_generation_before"]
assert runs["zoom-settle"]["settled_camera_unchanged"]
assert runs["100K-active-ink-laser"]["laser_canonical_mutation"] is False
assert runs["100K-active-ink-laser"]["pen_commit_count"] == 1
assert runs["100K-active-ink-laser"]["pen_handoff_pending"] == [1, 0]
assert runs["100K-active-ink-laser"]["laser_primitive_count"] > 0
print("PASS")
