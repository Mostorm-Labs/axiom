#!/usr/bin/env python3
"""Isolated production FullSceneCompiler guard for unverified Frame projection.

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

revision = "1bc0d1b639c3b6f4183e7ae419723fce1dd64736"
w19 = "b872353809d63baf5e26e7345e5d59b4c3d8797e"
shared = "552a8f07bb857513d2e2897c93122fb0f82b2ca5"
for ancestor in (w19, shared):
    subprocess.run(["git", "merge-base", "--is-ancestor", ancestor, revision], cwd=root, check=True)
facts = setup_environment(core=False, semantic=True, target="native", offline=True)
environment = facts["environment"]
semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                         Path(environment["AXIOM_PROTOC"]))
out = root / "out"
out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-frame-scene-", dir=out) as temp:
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
add_executable(w17_frame_projection_guard "${W17_ROOT}/runtime/scene/tests/frame_unverified_projection_test.cpp")
target_include_directories(w17_frame_projection_guard PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w17_frame_projection_guard PRIVATE canvas_runtime_scene)
add_subdirectory(runtime/scene/testing)
add_executable(w17_frame_coordinator_guard
  "${W17_ROOT}/runtime/scene/tests/incremental_runtime_coordinator_test.cpp"
  "${W17_ROOT}/runtime/scene/tests/incremental_runtime_full_oracle_adapter.cpp")
target_include_directories(w17_frame_coordinator_guard PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src"
  "${PROJECT_SOURCE_DIR}/runtime/interaction/include")
target_link_libraries(w17_frame_coordinator_guard PRIVATE canvas_runtime_scene_fakes)
add_executable(w17_frame_bound_guard "${W17_ROOT}/runtime/interaction/tests/w17_runtime_design_scene_test.cpp")
target_include_directories(w17_frame_bound_guard PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w17_frame_bound_guard PRIVATE canvas_runtime_editor)
target_compile_features(w17_frame_projection_guard PRIVATE cxx_std_20)
if(NOT MSVC)
  foreach(target w17_frame_projection_guard w17_frame_coordinator_guard w17_frame_bound_guard)
    target_compile_options(${target} PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
  endforeach()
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
    for target in ("w17_frame_projection_guard", "w17_frame_coordinator_guard", "w17_frame_bound_guard"):
        subprocess.run(["cmake", "--build", str(build), "--target", target, "-j", "2"], check=True)
        subprocess.run([str(build / target)], check=True)
        print(f"{target}: passed", flush=True)
print(f"W17 Frame projection guard passed against {revision}; test-injected state, no transaction")
