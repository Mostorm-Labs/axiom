#!/usr/bin/env python3
"""Isolated W17 scene/solver regressions against the shared source object.

The coordinator must first assign the local build window and its lock.
The injected ChangeSet exercises the real downstream coordinator, not admission.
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

revision = "615a38fb2fdc7de5819687e41ed8424a26ccef8a"
facts = setup_environment(core=False, semantic=True, target="native", offline=True)
environment = facts["environment"]
semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                         Path(environment["AXIOM_PROTOC"]))
out = root / "out"
out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-design-invalidation-", dir=out) as temp:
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
    for path in ("runtime/scene/src/incremental_runtime_coordinator.cpp",
                 "runtime/scene/src/scene_binding.cpp",
                 "runtime/scene/src/design_projection_fence.hpp",
                 "runtime/scene/tests/incremental_runtime_coordinator_test.cpp",
                 "runtime/interaction/src/canvas_editing_runtime.cpp",
                 "runtime/interaction/src/canvas_image_export.cpp",
                 "runtime/interaction/include/canvas/interaction/internal/intent_scene_changes.hpp"):
        (source / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / path, source / path)
    header = source / "runtime/interaction/include/canvas/interaction/canvas_editing_runtime.hpp"
    content = subprocess.check_output(["git", "show", "cc40b8588787472a623231c2539857ff6e968b0e:runtime/interaction/include/canvas/interaction/canvas_editing_runtime.hpp"], cwd=root, text=True)
    field = "std::uint64_t exactDemandResourceEpoch_=0,presentationResourceEpoch_=0;"
    hook = "if (!closed_ && std::this_thread::get_id() == ownerThread_) { ++presentationResourceEpoch_; resourceSceneInvalid_ = true; }"
    if content.count(field) != 1 or content.count(hook) != 1:
        raise SystemExit("shared Runtime header no longer matches the reviewed hook")
    content = content.replace(field, field + "\n  bool resourceSceneInvalid_ = false;")
    header.write_text(content)
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''
add_subdirectory(runtime/scene/testing)
add_executable(w17_scene_guard runtime/scene/tests/incremental_runtime_coordinator_test.cpp
  runtime/scene/tests/incremental_runtime_full_oracle_adapter.cpp)
target_include_directories(w17_scene_guard PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src" "${W17_ROOT}/runtime/interaction/include")
target_link_libraries(w17_scene_guard PRIVATE canvas_runtime_scene canvas_runtime_scene_fakes)
add_executable(w17_runtime_guard "${W17_ROOT}/runtime/interaction/tests/w17_runtime_design_scene_test.cpp")
target_include_directories(w17_runtime_guard PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w17_runtime_guard PRIVATE canvas_runtime_editor)
target_compile_features(w17_runtime_guard PRIVATE cxx_std_20)
add_executable(w17_frame_reflow "${W17_ROOT}/runtime/interaction/tests/frame_layout_test.cpp"
  "${W17_ROOT}/runtime/interaction/src/frame_layout.cpp")
target_include_directories(w17_frame_reflow PRIVATE "${W17_ROOT}/runtime/interaction/include")
target_compile_features(w17_frame_reflow PRIVATE cxx_std_20)
if(NOT MSVC)
  target_compile_options(w17_frame_reflow PRIVATE -Wall -Wextra -Wpedantic -Werror -ffp-contract=off)
endif()
''')
    build = work / "build"
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                    f"-DW17_ROOT={root}", "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF",
                    "-DCANVAS_BUILD_RF01=ON", "-DCANVAS_RF01_BUILD_TESTS=ON",
                    "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={skia}",
                    "-DCANVAS_SKIA_SDK_VARIANT=release",
                    "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                    "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                    *semantic_args], check=True)
    for target, executable in (("w17_scene_guard", "w17_scene_guard"),
                               ("w17_frame_reflow", "w17_frame_reflow"),
                               ("w17_runtime_guard", "w17_runtime_guard")):
        subprocess.run(["cmake", "--build", str(build), "--target", target, "-j", "2"], check=True)
        subprocess.run([str(build / executable)], check=True)
print(f"W17 scene and solver tests passed against {revision}")
