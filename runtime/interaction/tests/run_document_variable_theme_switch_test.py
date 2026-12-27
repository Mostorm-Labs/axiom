#!/usr/bin/env python3
"""Verify the current tree's W19 target in an existing Release Ninja build.

Configure with BUILD_TESTING, CANVAS_BUILD_RENDER, CANVAS_BUILD_SEMANTIC,
CANVAS_SEMANTIC_ENABLE_PROTOBUF and CMAKE_EXPORT_COMPILE_COMMANDS enabled.
No sources are staged or overlaid.
"""
import argparse
import json
from pathlib import Path
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[3]
TARGET = "merge_variable_theme_switch"
INTERACTION = ROOT / "runtime/interaction"


def verify_compilation(build):
    commands = json.loads((build / "compile_commands.json").read_text())

    def flags_for(relative, target):
        source = INTERACTION / relative
        matches = [item for item in commands if Path(item["file"]).name == source.name]
        if len(matches) != 1:
            raise SystemExit(f"Expected one compilation of {source.name}, found {len(matches)}")
        item = matches[0]
        directory = Path(item["directory"])
        flags = shlex.split(item["command"])
        if (directory / item["file"]).resolve() != source.resolve(strict=True):
            raise SystemExit(f"Foreign compilation source for {source.name}")
        if f"{target}.dir" not in Path(item["output"]).parts:
            raise SystemExit(f"{source.name} must be compiled by {target}")
        return flags

    flags = flags_for("tests/document_variable_theme_switch_test.cpp", TARGET)
    assertions = [flag for flag in flags if flag in ("-DNDEBUG", "-UNDEBUG")]
    if "-DNDEBUG" not in assertions or assertions[-1] != "-UNDEBUG":
        raise SystemExit("Expected -UNDEBUG after the last Release -DNDEBUG")
    if "-DCANVAS_SEMANTIC_PROTOBUF=1" not in flags:
        raise SystemExit("The W19 operation codec checks require Protobuf")
    flags_for("src/canvas_editing_runtime.cpp", "canvas_runtime_editor")
    flags_for("src/document_variable_instance_colors_owner.cpp", "canvas_runtime_editor")
    for name in ("resolution", "frame_values", "object_values", "instance_colors"):
        flags_for(f"src/document_variable_{name}.cpp", "canvas_runtime_interaction")
    links = subprocess.check_output(["ninja", "-C", build, "-t", "commands", TARGET], text=True)
    linked = {Path(token).name for token in shlex.split(links.splitlines()[-1])}
    if not {"libcanvas_runtime_editor.a", "libcanvas_runtime_interaction.a"} <= linked:
        raise SystemExit("Expected the production editor and interaction libraries")
    print("Verified current production sources, link, Protobuf and Release assertions", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    build = parser.parse_args().build.resolve(strict=True)
    cache = (build / "CMakeCache.txt").read_text().splitlines()
    if f"CMAKE_HOME_DIRECTORY:INTERNAL={ROOT}" not in cache or "CMAKE_BUILD_TYPE:STRING=Release" not in cache:
        raise SystemExit("Expected a Release build configured from this worktree")
    subprocess.run(["cmake", "--build", build, "--target", TARGET, "-j", "1"], check=True)
    verify_compilation(build)
    subprocess.run(["ctest", "--test-dir", build, "--no-tests=error", "-V", "-R", f"^{TARGET}$"], check=True)


if __name__ == "__main__":
    main()
