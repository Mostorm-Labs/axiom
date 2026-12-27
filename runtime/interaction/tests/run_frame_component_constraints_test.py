#!/usr/bin/env python3
"""Check W17 structural proposals against pinned, unmerged W18 headers."""
import argparse
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile

root = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser()
parser.add_argument("--sanitize", action="store_true")
args = parser.parse_args()
revision = "6f029ecbf59de7a7e4cc94a1a8b25edc74b7a96d"
shared_revision = "938dbfcf9c30ff4654c9e7083c537ec385a9d202"
with tempfile.TemporaryDirectory(prefix=".w17-component-", dir=root) as temp:
    work = Path(temp)
    archive = work / "headers.tar"
    subprocess.run(["git", "archive", "--format=tar", "-o", str(archive), shared_revision, "runtime/semantic/include"], cwd=root, check=True)
    with tarfile.open(archive) as source:
        source.extractall(work, filter="data")
    for name in ("component_document_graph.hpp", "component_expansion_candidate.hpp"):
        relative = f"runtime/semantic/include/canvas/semantic/{name}"
        (work / relative).write_bytes(subprocess.check_output(["git", "show", f"{revision}:{relative}"], cwd=root))
    exe = work / "frame-component-test"
    flags = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"] if args.sanitize else []
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Werror", *flags,
                    "-I", str(work / "runtime/semantic/include"), "-I", str(root / "runtime/interaction/include"),
                    "-I", str(root / "runtime/foundation/include"),
                    str(root / "runtime/interaction/src/frame_component_constraints.cpp"),
                    str(root / "runtime/interaction/tests/frame_component_constraints_test.cpp"), "-o", str(exe)], cwd=root, check=True)
    subprocess.run([str(exe)], cwd=root, check=True)
print(f"Frame component constraint proposals passed against {revision} and {shared_revision}")
