#!/usr/bin/env python3
"""Exercise real Composition publication with the W17 changes, in isolation.

Run only after the coordinator hands off the local build lock.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root))
from tools.setup_build_environment import setup_environment
from tools.semantic.cmake_consumer import consumer_cmake_arguments

reference = "1766dcd9c6ff72124a5e72d795fdd39f3752f188"
hook = "147459c9bccc2302936003ac493eed9e740bf9c6"
dependencies = Path(os.environ.get("AXIOM_W17_DEPS", (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps")))).resolve(strict=True)
skia_store = dependencies / "skia-sdk"
skia = skia_store / "macos-arm64-metal/release"
subprocess.run(["python3", "tools/skia/fetch.py", "--profile", "tools/skia/profiles/r1-full-v1.json",
                "--lock", "r1-full-skia-sdk.lock.json", "--target", "macos-arm64-metal", "--variant", "release",
                "--install-root", str(skia_store), "--offline"], cwd=root, check=True)
for name, digest in (("Roboto-Regular.ttf", "466989fd178ca6ed13641893b7003e5d6ec36e42c2a816dee71f87b775ea097f"),
                     ("NotoSansCJK-VF-subset.otf.ttc", "e7f71fc8aec139bb21cc541067eabb162b87aeeac0ccfcb3c835a20d0cee340a")):
    if hashlib.sha256((skia / "resources/fonts" / name).read_bytes()).hexdigest() != digest:
        raise SystemExit(f"font hash mismatch: {name}")
latin_font = root / "assets/fonts/imported/NotoSansLatin/NotoSans-Latin-Regular.ttf"
if hashlib.sha256(latin_font.read_bytes()).hexdigest() != "bb503d94910220312c70ffcec3612e5ccf082405b72c7da273d5ca904838f905":
    raise SystemExit("repository Noto Sans Latin hash mismatch")
facts = setup_environment(core=False, semantic=True, target="native", offline=True)["environment"]
semantic_args = consumer_cmake_arguments(Path(facts["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(facts["AXIOM_PROTOC"]))
out = root / "out"; out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-resource-scene-", dir=out) as temp:
    work = Path(temp); source = work / "source"; source.mkdir(); archive = work / "source.tar"
    subprocess.run(["git", "archive", "-o", str(archive), reference], cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    pinned_latin = source / "assets/fonts/imported/NotoSansLatin/NotoSans-Latin-Regular.ttf"
    if hashlib.sha256(pinned_latin.read_bytes()).hexdigest() != "bb503d94910220312c70ffcec3612e5ccf082405b72c7da273d5ca904838f905":
        raise SystemExit("shared revision Noto Sans Latin hash mismatch")
    json_source = (dependencies / "nlohmann-json").resolve(strict=True)
    expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
    if subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip() != expected:
        raise SystemExit("nlohmann-json revision mismatch")
    (source / ".deps").mkdir(exist_ok=True)
    (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
    paths = ("runtime/interaction/src/canvas_editing_runtime.cpp", "runtime/interaction/src/canvas_image_export.cpp",
             "runtime/interaction/src/frame_layout.cpp", "runtime/interaction/src/frame_layout_scoped_text.cpp",
             "runtime/interaction/include/canvas/interaction/internal/intent_scene_changes.hpp",
             "runtime/interaction/include/canvas/interaction/internal/frame_layout.hpp",
             "runtime/interaction/include/canvas/interaction/internal/frame_layout_document.hpp",
             "runtime/interaction/include/canvas/interaction/internal/frame_layout_scoped_text.hpp",
             "runtime/text/include/canvas/text/text_layout.hpp", "runtime/text/src/text_layout.cpp",
             "runtime/text/include/canvas/text/internal/frame_font_metadata.hpp",
             "runtime/text/include/canvas/text/internal/scoped_font_observation.hpp",
             "runtime/text/src/scoped_font_observation.cpp", "runtime/scene/src/design_projection_fence.hpp",
             "runtime/scene/src/incremental_runtime_coordinator.cpp", "runtime/scene/src/scene_binding.cpp")
    for path in paths:
        (source / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / path, source / path)
    header_path = "runtime/interaction/include/canvas/interaction/canvas_editing_runtime.hpp"
    content = subprocess.check_output(["git", "show", f"{hook}:{header_path}"], cwd=root, text=True)
    field = "std::uint64_t exactDemandResourceEpoch_=0,presentationResourceEpoch_=0;"
    if content.count(field) != 1 or "resourceSceneInvalid_ = true;" not in content:
        raise SystemExit("resource hook mismatch")
    (source / header_path).write_text(content.replace(field, field + "\n  bool resourceSceneInvalid_ = false;"))
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''
target_sources(canvas_runtime_text PRIVATE "${PROJECT_SOURCE_DIR}/runtime/text/src/scoped_font_observation.cpp")
add_executable(w17_resource_scene "${W17_ROOT}/runtime/interaction/tests/w17_composition_resource_scene_test.cpp"
  runtime/interaction/src/frame_layout.cpp runtime/interaction/src/frame_layout_scoped_text.cpp)
target_link_libraries(w17_resource_scene PRIVATE canvas_runtime_composition)
target_compile_definitions(w17_resource_scene PRIVATE AXIOM_RUNTIME_QUALIFICATION=1
  W17_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/Roboto-Regular.ttf"
  W17_CJK_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/NotoSansCJK-VF-subset.otf.ttc"
  W17_LATIN_FONT_PATH="${PROJECT_SOURCE_DIR}/assets/fonts/imported/NotoSansLatin/NotoSans-Latin-Regular.ttf")
target_compile_options(w17_resource_scene PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror -ffp-contract=off)
''')
    build = work / "build"
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW17_ROOT={root}",
                    "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON",
                    "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                    "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={skia}",
                    "-DCANVAS_SKIA_SDK_VARIANT=release", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", *semantic_args], check=True)
    subprocess.run(["cmake", "--build", str(build), "--target", "w17_resource_scene", "-j", "2"], check=True)
    subprocess.run([str(build / "w17_resource_scene")], check=True)
print(f"Real Composition resource scene passed against {reference} and {hook}")
