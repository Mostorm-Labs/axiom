"""Build the complete C1 fixture tree and check it against the accepted inventory."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ACCEPTED = ROOT / "corpus/semantic/v1/g1-04-c/generated"
DERIVED = Path("inputs/C1-SIZE-HARD-LIMIT.json")


def files(root):
    return {p.relative_to(root) for p in root.rglob("*") if p.is_file()}


def verify(output):
    tracked = files(ACCEPTED)
    if DERIVED in tracked or files(output) != tracked | {DERIVED}:
        raise ValueError("unexpected C1 fixture inventory")
    for path in sorted(tracked):
        if (output / path).read_bytes() != (ACCEPTED / path).read_bytes():
            raise ValueError(f"fixture differs from accepted corpus: {path}")
    manifest = json.loads((ACCEPTED / "manifest.json").read_bytes())
    if len(manifest["entries"]) != 90 or manifest["blockingCaseCount"] != 90:
        raise ValueError("expected 90 blocking cases")
    expected, = (e["input"] for e in manifest["entries"] if e["input"]["path"] == DERIVED.as_posix())
    data = (output / DERIVED).read_bytes()
    if len(data) != expected["bytes"] or hashlib.sha256(data).hexdigest() != expected["sha256"]:
        raise ValueError(f"fixture digest mismatch: {DERIVED}")


if __name__ == "__main__":
    output = Path(sys.argv[1]).resolve()
    if output.is_relative_to(ROOT):
        raise ValueError("use a build directory outside verification/")
    # Always start empty. A previous successful build must never mask a missing output.
    with tempfile.TemporaryDirectory() as directory:
        fresh = Path(directory)
        subprocess.run([sys.executable, ROOT / "fixture-author/compile_g1_04_c.py",
                        "--output", fresh], check=True)
        verify(fresh)
        shutil.copytree(fresh, output, dirs_exist_ok=True)
    verify(output)
