"""Overlay the exact W18 production registration on an isolated shared archive."""
import subprocess

W18_TARGET = "7d54b4c6756788bf8a82770337c5950fa1dacf74"
W18_IMPLEMENTATION = "dd4091004938e45e1f1b54008b69d9d8feae491f"


def stage(root, source, archive):
    subprocess.run(["git", "archive", "-o", str(archive), W18_IMPLEMENTATION,
                    "runtime/semantic/src/component_expansion_candidate.cpp",
                    "runtime/semantic/src/component_expansion_after_audit.hpp",
                    "runtime/semantic/include/canvas/semantic/component_expansion_candidate.hpp"],
                   cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    diff = subprocess.check_output(["git", "show", "--format=", W18_TARGET, "--",
                                    "runtime/semantic/CMakeLists.txt"], cwd=root)
    subprocess.run(["patch", "-p1", "-t"], input=diff, cwd=source, check=True)
