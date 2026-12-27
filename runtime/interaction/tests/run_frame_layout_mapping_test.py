#!/usr/bin/env python3
"""Compare against one local Git object without installing the candidate header."""
import os
import argparse
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser()
parser.add_argument("--sanitize", action="store_true", help="enable address and undefined behavior sanitizers")
args = parser.parse_args()
revision = "0365f25e814cf7d9e8534f54540f83dc66cb338b"
header = "runtime/semantic/include/canvas/semantic/design_state.hpp"
with tempfile.TemporaryDirectory(prefix=".w17-mapping-", dir=root) as temp:
    temp_path = Path(temp)
    target = temp_path / "canvas/semantic/design_state.hpp"
    target.parent.mkdir(parents=True)
    target.write_bytes(subprocess.check_output(["git", "show", f"{revision}:{header}"], cwd=root))
    executable = temp_path / "mapping-test"
    flags = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if args.sanitize else []
    subprocess.run([
        os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-Wall", "-Wextra",
        "-Wpedantic", "-Werror", "-ffp-contract=off",
        *flags,
        "-I", str(temp_path), "-I", str(root / "runtime/interaction/include"),
        "-I", str(root / "runtime/semantic/include"), "-I", str(root / "runtime/foundation/include"),
        str(root / "runtime/interaction/src/frame_layout.cpp"),
        str(root / "runtime/interaction/tests/frame_layout_mapping_test.cpp"), "-o", str(executable),
    ], check=True, cwd=root)
    subprocess.run([str(executable)], check=True, cwd=root)
print(f"Frame layout mapping comparison passed against {revision}")
