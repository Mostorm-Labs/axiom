#!/usr/bin/env python3
"""Isolated retired-ledger root scene rejection against the repository contract object.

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

revision = "bdbd53729277b2b33442f714ec4066467b48ff76"
facts = setup_environment(core=False, semantic=True, target="native", offline=True)
environment = facts["environment"]
semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                         Path(environment["AXIOM_PROTOC"]))
out = root / "out"
out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-retired-root-", dir=out) as temp:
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
    # Overlay only the reviewed W17 scene changes into the temporary archive.
    for relative in ("runtime/scene/src/runtime_scene_projection.cpp", "runtime/scene/src/scene.cpp",
                     "runtime/scene/src/dependent_scene_edit.cpp", "runtime/scene/src/hierarchy_geometry.cpp",
                     "runtime/scene/src/design_projection_fence.hpp", "runtime/scene/include/canvas/scene/scene_types.hpp"):
        shutil.copyfile(root / relative, source / relative)
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''
add_executable(w17_retired_root_scene "${W17_ROOT}/runtime/interaction/tests/frame_retired_root_scene_test.cpp")
target_include_directories(w17_retired_root_scene PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w17_retired_root_scene PRIVATE canvas_runtime_editor)
target_compile_features(w17_retired_root_scene PRIVATE cxx_std_20)
if(NOT MSVC)
  target_compile_options(w17_retired_root_scene PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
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
    subprocess.run(["cmake", "--build", str(build), "--target", "w17_retired_root_scene", "-j", "2"], check=True)
    subprocess.run([str(build / "w17_retired_root_scene")], check=True)
print(f"W17 retired-root fail-closed and legacy recovery passed against {revision}; root injected, no transaction")
