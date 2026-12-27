#!/usr/bin/env python3
"""Exercise the real W19 text projection with a locked Skia SDK, in this tree only."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = "5bf192d94de3fbe02d7794eac4dc74b7cc334d95"
W17_REFERENCE = "35933dc69a03b193892c82a4074bd5d3137408da"
DEFAULT_SDK = (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps") + '/skia-sdk/macos-arm64-metal/release')
FONT_HASH = "466989fd178ca6ed13641893b7003e5d6ec36e42c2a816dee71f87b775ea097f"
CJK_HASH = "e7f71fc8aec139bb21cc541067eabb162b87aeeac0ccfcb3c835a20d0cee340a"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--skia-sdk", default=DEFAULT_SDK)
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    sdk = Path(args.skia_sdk).resolve(strict=True)
    manifest = json.loads((sdk / "manifest.json").read_text())
    lock = json.loads((ROOT / "r1-full-skia-sdk.lock.json").read_text())
    expected = lock["targets"]["macos-arm64-metal"]["variants"]["release"]["sdk_id"]
    if manifest.get("sdk_id") != expected:
        raise SystemExit("Skia SDK identity does not match the repository lock")
    font = sdk / "resources/fonts/Roboto-Regular.ttf"
    if hashlib.sha256(font.read_bytes()).hexdigest() != FONT_HASH:
        raise SystemExit("Roboto fixture does not match the locked font hash")
    cjk = sdk / "resources/fonts/NotoSansCJK-VF-subset.otf.ttc"
    if hashlib.sha256(cjk.read_bytes()).hexdigest() != CJK_HASH:
        raise SystemExit("Noto fixture does not match the locked font hash")
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-text-font-", dir=out) as temp:
        work = Path(temp)
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE,
                        "runtime/semantic/include", "runtime/semantic/src", "runtime/foundation/include"], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(work)], check=True)
        w17 = work / "w17"
        w17.mkdir()
        subprocess.run(["git", "archive", "-o", str(archive), W17_REFERENCE,
                        "runtime/text/include", "runtime/text/src"], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(w17)], check=True)
        # Paths are passed through CMake cache variables, not interpolated in code.
        (work / "CMakeLists.txt").write_text('''cmake_minimum_required(VERSION 3.20)
project(w19_font LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(CanvasSkia CONFIG REQUIRED PATHS "${W19_SDK}/lib/cmake/CanvasSkia" NO_DEFAULT_PATH)
add_executable(w19_font
 "${W19_ROOT}/runtime/interaction/tests/document_variable_text_font_test.cpp"
 "${W19_ROOT}/runtime/interaction/src/document_variable_resolution.cpp"
 "${W19_ROOT}/runtime/interaction/src/document_variable_object_values.cpp"
 "${CMAKE_CURRENT_LIST_DIR}/runtime/semantic/src/text_range_transform.cpp"
 "${CMAKE_CURRENT_LIST_DIR}/runtime/semantic/src/rich_text_state_plan.cpp"
 "${CMAKE_CURRENT_LIST_DIR}/runtime/semantic/src/semantic_types.cpp"
 "${CMAKE_CURRENT_LIST_DIR}/runtime/semantic/src/operation_state_validator.cpp"
 "${CMAKE_CURRENT_LIST_DIR}/w17/runtime/text/src/text_layout.cpp" "${CMAKE_CURRENT_LIST_DIR}/w17/runtime/text/src/sha256.cpp"
 "${CMAKE_CURRENT_LIST_DIR}/w17/runtime/text/src/scoped_font_observation.cpp")
target_include_directories(w19_font PRIVATE "${CMAKE_CURRENT_LIST_DIR}/runtime/semantic/include" "${CMAKE_CURRENT_LIST_DIR}/runtime/semantic/src"
 "${CMAKE_CURRENT_LIST_DIR}/runtime/foundation/include" "${CMAKE_CURRENT_LIST_DIR}/w17/runtime/text/include")
target_compile_definitions(w19_font PRIVATE CANVAS_TEXT_HAS_SKIA=1 W19_FONT_PATH="${CanvasSkia_FONT_PATH}" W19_CJK_FONT_PATH="${CanvasSkia_CJK_FONT_PATH}")
target_compile_options(w19_font PRIVATE -Wall -Wextra -Wpedantic -Werror -ffunction-sections -UNDEBUG)
target_link_options(w19_font PRIVATE -Wl,-dead_strip)
target_link_libraries(w19_font PRIVATE CanvasSkia::Paragraph)
''')
        cmd = ["cmake", "-S", str(work), "-B", str(work / "build"), "-G", "Ninja",
               "-DCMAKE_BUILD_TYPE=Debug", f"-DW19_ROOT={ROOT}", f"-DW19_SDK={sdk}"]
        if args.sanitize:
            cmd.extend(["-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer",
                        "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"])
        subprocess.run(cmd, check=True)
        subprocess.run(["cmake", "--build", str(work / "build"), "-j", "2"], check=True)
        subprocess.run([str(work / "build/w19_font")], check=True)


if __name__ == "__main__":
    main()
