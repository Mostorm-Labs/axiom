#!/usr/bin/env python3
"""Isolated W17 consumer preparation tests; acquire the assigned build lock first.

The geometry is test-injected and does not admit or publish a Frame.  The
intent publication case uses an ordinary object and a test-injected store.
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

shared = "b2cab90ce25b11269b188adf83c8f48a563dea26"
paths = (
    "runtime/scene/include/canvas/scene/derived_geometry.hpp",
    "runtime/scene/src/direct_render_scene.cpp",
    "runtime/scene/src/incremental_runtime_coordinator.cpp",
    "runtime/interaction/src/region_selection_geometry.cpp",
)
tests = (
    "runtime/scene/tests/derived_geometry_test.cpp",
    "runtime/scene/tests/incremental_runtime_coordinator_test.cpp",
    "runtime/interaction/tests/frame_region_geometry_test.cpp",
)
subprocess.run(["git", "diff", "--quiet", "HEAD", "--", *paths, *tests], cwd=root, check=True)
revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
print(f"W17 {revision}; shared {shared}; Release with assertions enabled", flush=True)
facts = setup_environment(core=False, semantic=True, target="native", offline=True)
environment = facts["environment"]
semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                         Path(environment["AXIOM_PROTOC"]))
out = root / "out"
out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-frame-consumer-", dir=out) as temp:
    work = Path(temp)
    source = work / "source"
    source.mkdir()
    archive = work / "shared.tar"
    subprocess.run(["git", "archive", "-o", str(archive), shared], cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    deps = Path(os.environ.get("AXIOM_W17_DEPS", (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps"))))
    skia_store = deps / "skia-sdk"
    skia = skia_store / "macos-arm64-metal/release"
    subprocess.run(["python3", "tools/skia/fetch.py", "--profile", "tools/skia/profiles/r1-full-v1.json",
                    "--lock", "r1-full-skia-sdk.lock.json", "--target", "macos-arm64-metal",
                    "--variant", "release", "--install-root", str(skia_store), "--offline"], cwd=root, check=True)
    json_source = (deps / "nlohmann-json").resolve(strict=True)
    expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
    found = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
    if found != expected:
        raise SystemExit("locked nlohmann-json revision mismatch")
    (source / ".deps").mkdir(exist_ok=True)
    (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
    for relative in paths:
        shutil.copyfile(root / relative, source / relative)
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''
add_subdirectory(runtime/scene/testing)
add_executable(w17_intent_gate "${W17_ROOT}/runtime/scene/tests/incremental_runtime_coordinator_test.cpp"
  "${W17_ROOT}/runtime/scene/tests/incremental_runtime_full_oracle_adapter.cpp")
target_include_directories(w17_intent_gate PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src"
  "${PROJECT_SOURCE_DIR}/runtime/interaction/include")
target_link_libraries(w17_intent_gate PRIVATE canvas_runtime_scene_fakes)
add_executable(w17_frame_hit "${W17_ROOT}/runtime/scene/tests/derived_geometry_test.cpp")
target_link_libraries(w17_frame_hit PRIVATE canvas_runtime_scene)
add_executable(w17_frame_region "${W17_ROOT}/runtime/interaction/tests/frame_region_geometry_test.cpp")
target_link_libraries(w17_frame_region PRIVATE canvas_runtime_editor)
foreach(target w17_intent_gate w17_frame_hit w17_frame_region)
  target_compile_features(${target} PRIVATE cxx_std_20)
  if(NOT MSVC)
    target_compile_options(${target} PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
  endif()
endforeach()
''')
    build = work / "build"
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW17_ROOT={root}",
                    "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON",
                    "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={skia}",
                    "-DCANVAS_SKIA_SDK_VARIANT=release", "-DCANVAS_BUILD_SEMANTIC=ON",
                    "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF",
                    "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", *semantic_args], check=True)
    for target in ("w17_intent_gate", "w17_frame_hit", "w17_frame_region"):
        subprocess.run(["cmake", "--build", str(build), "--target", target, "-j", "2"], check=True)
        subprocess.run([str(build / target)], check=True)
        print(f"{target}: passed", flush=True)
