#!/usr/bin/env python3
"""Isolated same-scope Frame spacing and text against the integration object.

Requires a coordinator-assigned build window and its lock. Design state is
privately injected for testing; this is not a transaction or persistence test.
"""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root))
from tools.setup_build_environment import setup_environment
from tools.semantic.cmake_consumer import consumer_cmake_arguments

revision = "46aaf3780a22353c6a3a07f1d43dfb8451564543"
w19 = "b872353809d63baf5e26e7345e5d59b4c3d8797e"
shared = "834c722f99ef02d82d15ba0236498f7e698ca3d4"
for ancestor in (w19, shared):
    subprocess.run(["git", "merge-base", "--is-ancestor", ancestor, revision], cwd=root, check=True)
facts = setup_environment(core=False, semantic=True, target="native", offline=True)
environment = facts["environment"]
semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                         Path(environment["AXIOM_PROTOC"]))
out = root / "out"
out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-themed-measure-", dir=out) as temp:
    work = Path(temp)
    source = work / "source"
    source.mkdir()
    archive = work / "candidate.tar"
    subprocess.run(["git", "archive", "-o", str(archive), revision], cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    dependencies = Path(os.environ.get("AXIOM_W17_DEPS", (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps"))))
    skia_store = dependencies / "skia-sdk"
    skia = skia_store / "macos-arm64-metal/release"
    subprocess.run(["python3", "tools/skia/fetch.py", "--profile", "tools/skia/profiles/r1-full-v1.json",
                    "--lock", "r1-full-skia-sdk.lock.json", "--target", "macos-arm64-metal", "--variant", "release",
                    "--install-root", str(skia_store), "--offline"], cwd=root, check=True)
    json_source = (dependencies / "nlohmann-json").resolve(strict=True)
    expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
    found = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
    if found != expected:
        raise SystemExit("locked nlohmann-json revision mismatch")
    (source / ".deps").mkdir(exist_ok=True)
    (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
    # Overlay only W17-owned mapping files; W19 and all shared sources come
    # unchanged from the exact integration object. Registration below is for
    # this temporary test target only, not a change to the integration tree.
    for relative in ("runtime/interaction/src/frame_layout_candidate.hpp",
                     "runtime/interaction/src/frame_layout_document.cpp",
                     "runtime/interaction/src/frame_layout_themed_text.cpp"):
        shutil.copyfile(root / relative, source / relative)
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''
add_executable(w17_themed_frame "${W17_ROOT}/runtime/interaction/tests/frame_layout_themed_text_test.cpp")
target_include_directories(w17_themed_frame PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/include"
  "${PROJECT_SOURCE_DIR}/runtime/interaction/src" "${PROJECT_SOURCE_DIR}/runtime/interaction/tests"
  "${PROJECT_SOURCE_DIR}/runtime/semantic/include" "${PROJECT_SOURCE_DIR}/runtime/semantic/src"
  "${W17_ROOT}/runtime/interaction/include")
target_compile_definitions(w17_themed_frame PRIVATE AXIOM_RUNTIME_QUALIFICATION=1
  W17_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/Roboto-Regular.ttf")
target_link_libraries(w17_themed_frame PRIVATE canvas_runtime_composition)
target_compile_features(w17_themed_frame PRIVATE cxx_std_20)
if(NOT MSVC)
  target_compile_options(w17_themed_frame PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror -ffp-contract=off)
endif()
''')
    build = work / "build"
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                    f"-DW17_ROOT={root}", "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF",
                    "-DCANVAS_BUILD_RENDER=ON",
                    "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={skia}",
                    "-DCANVAS_SKIA_SDK_VARIANT=release",
                    "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                    "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                    *semantic_args], check=True)
    subprocess.run(["cmake", "--build", str(build), "--target", "w17_themed_frame", "-j", "2"], check=True)
    subprocess.run([str(build / "w17_themed_frame")], check=True)
print(f"W17 same-scope themed measurement passed against {revision}; test-injected state, no transaction")
