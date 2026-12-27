#!/usr/bin/env python3
"""Build only W17 sources against the pinned shared header snapshot, not a merge."""
import os
from pathlib import Path
import subprocess
import tarfile
import tempfile

root = Path(__file__).resolve().parents[3]
revision = "5bf192d94de3fbe02d7794eac4dc74b7cc334d95"
skia_store = Path(os.environ.get("AXIOM_W17_SKIA_STORE", (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps") + '/skia-sdk'))).resolve()
subprocess.run(["python3", "tools/skia/fetch.py", "--profile", "tools/skia/profiles/r1-full-v1.json",
                "--lock", "r1-full-skia-sdk.lock.json", "--target", "macos-arm64-metal", "--variant", "release",
                "--install-root", str(skia_store), "--offline"], cwd=root, check=True)
with tempfile.TemporaryDirectory(prefix=".w17-document-", dir=root) as temp:
    work = Path(temp)
    archive = work / "headers.tar"
    subprocess.run(["git", "archive", "--format=tar", "-o", str(archive), revision, "runtime/semantic/include",
                    "runtime/semantic/src/object_store_mutator.hpp", "runtime/interaction/include/canvas/interaction/canvas_editing_runtime.hpp",
                    "runtime/composition/include/canvas/runtime/internal/runtime_composition_core.hpp"], cwd=root, check=True)
    with tarfile.open(archive) as source:
        source.extractall(work, filter="data")
    cmake = f'''cmake_minimum_required(VERSION 3.30)
project(w17_document LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(CanvasSkia CONFIG REQUIRED PATHS "{skia_store}/macos-arm64-metal/release/lib/cmake/CanvasSkia" NO_DEFAULT_PATH)
add_executable(w17_document
  "{root}/runtime/interaction/src/frame_layout.cpp"
  "{root}/runtime/interaction/src/frame_layout_text.cpp"
  "{root}/runtime/interaction/src/frame_layout_document.cpp"
  "{root}/runtime/interaction/src/frame_layout_owner.cpp"
  "{root}/runtime/interaction/src/frame_layout_scoped_text.cpp"
  "{root}/runtime/text/src/text_layout.cpp"
  "{root}/runtime/text/src/sha256.cpp"
  "{root}/runtime/text/src/scoped_font_observation.cpp"
  "{root}/runtime/interaction/tests/frame_layout_document_test.cpp")
target_include_directories(w17_document PRIVATE "{work}/runtime/semantic/include" "{work}/runtime/semantic/src" "{root}/runtime/interaction/tests/fixtures/frame_owner" "{root}/runtime/interaction/include" "{root}/runtime/text/include" "{root}/runtime/foundation/include")
target_compile_definitions(w17_document PRIVATE CANVAS_TEXT_HAS_SKIA=1 SK_RELEASE W17_FONT_PATH="${{CanvasSkia_FONT_PATH}}")
target_compile_options(w17_document PRIVATE -Wall -Wextra -Wpedantic -Werror -ffp-contract=off -ffunction-sections -fdata-sections)
target_link_options(w17_document PRIVATE -Wl,-dead_strip)
target_link_libraries(w17_document PRIVATE CanvasSkia::Paragraph)
file(GLOB runtime_includes "{root}/runtime/*/include")
add_library(w17_real_owner OBJECT "{root}/runtime/interaction/src/frame_layout_owner.cpp" "{root}/runtime/interaction/src/frame_layout_document.cpp" "{root}/runtime/interaction/src/frame_layout_scoped_text.cpp")
target_include_directories(w17_real_owner PRIVATE "{work}/runtime/semantic/include" "{work}/runtime/interaction/include" "{work}/runtime/composition/include" ${{runtime_includes}})
target_compile_options(w17_real_owner PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_library(w17_real_composition_test OBJECT "{root}/runtime/interaction/tests/frame_layout_scoped_composition_test.cpp")
target_include_directories(w17_real_composition_test PRIVATE "{work}/runtime/semantic/include" "{work}/runtime/interaction/include" "{work}/runtime/composition/include" ${{runtime_includes}})
target_compile_definitions(w17_real_composition_test PRIVATE AXIOM_RUNTIME_QUALIFICATION=1 W17_FONT_PATH="${{CanvasSkia_FONT_PATH}}" W17_CJK_FONT_PATH="${{CanvasSkia_CJK_FONT_PATH}}")
target_compile_options(w17_real_composition_test PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
'''
    (work / "CMakeLists.txt").write_text(cmake, encoding="utf8")
    subprocess.run(["cmake", "-S", str(work), "-B", str(work / "build"), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"], check=True, cwd=root)
    subprocess.run(["cmake", "--build", str(work / "build"), "-j", "3"], check=True, cwd=root)
    subprocess.run([str(work / "build/w17_document")], check=True, cwd=root)
print(f"Frame document adapter passed against {revision}")
