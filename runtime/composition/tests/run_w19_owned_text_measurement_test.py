#!/usr/bin/env python3
"""Build the real Composition and W19 consumer in an isolated local tree."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = "5bf192d94de3fbe02d7794eac4dc74b7cc334d95"
W17 = "35933dc69a03b193892c82a4074bd5d3137408da"
DEFAULT_DEPS = (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps"))
FONT_HASH = "466989fd178ca6ed13641893b7003e5d6ec36e42c2a816dee71f87b775ea097f"
CJK_HASH = "e7f71fc8aec139bb21cc541067eabb162b87aeeac0ccfcb3c835a20d0cee340a"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--deps-root", default=DEFAULT_DEPS)
    parser.add_argument("--configure-only", action="store_true")
    args = parser.parse_args()
    deps = Path(args.deps_root).resolve(strict=True)
    sdk = deps / "skia-sdk/macos-arm64-metal/release"
    lock = json.loads((ROOT / "r1-full-skia-sdk.lock.json").read_text())
    manifest = json.loads((sdk / "manifest.json").read_text())
    if manifest.get("sdk_id") != lock["targets"]["macos-arm64-metal"]["variants"]["release"]["sdk_id"]:
        raise SystemExit("Skia SDK identity differs from lock")
    if hashlib.sha256((sdk / "resources/fonts/Roboto-Regular.ttf").read_bytes()).hexdigest() != FONT_HASH:
        raise SystemExit("Roboto font hash differs from lock")
    if hashlib.sha256((sdk / "resources/fonts/NotoSansCJK-VF-subset.otf.ttc").read_bytes()).hexdigest() != CJK_HASH:
        raise SystemExit("Noto font hash differs from lock")
    json_source = (deps / "nlohmann-json").resolve(strict=True)
    core_lock = json.loads((ROOT / "deps.lock.json").read_text())
    revision = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
    if revision != core_lock["dependencies"]["nlohmann_json"]["commit"]:
        raise SystemExit("nlohmann-json revision differs from lock")
    out = ROOT / "out"; out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-owned-", dir=out) as temp:
        work = Path(temp); source = work / "source"; source.mkdir(); archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        subprocess.run(["git", "archive", "-o", str(archive), W17, "runtime/text/include", "runtime/text/src"], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        with (source / "runtime/text/CMakeLists.txt").open("a") as cmake:
            cmake.write("\ntarget_sources(canvas_runtime_text PRIVATE src/scoped_font_observation.cpp)\n")
        (source / ".deps").mkdir(exist_ok=True)
        (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''\nadd_executable(w19_owned
 "${W19_ROOT}/runtime/composition/tests/w19_owned_text_measurement_test.cpp"
 "${W19_ROOT}/runtime/composition/tests/w19_owned_text_measurement.cpp"
 "${W19_ROOT}/runtime/interaction/src/document_variable_resolution.cpp"
 "${W19_ROOT}/runtime/interaction/src/document_variable_object_values.cpp")
target_link_libraries(w19_owned PRIVATE canvas_runtime_composition)
target_include_directories(w19_owned PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_compile_definitions(w19_owned PRIVATE AXIOM_RUNTIME_QUALIFICATION=1 W19_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/Roboto-Regular.ttf" W19_CJK_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/NotoSansCJK-VF-subset.otf.ttc")
target_compile_options(w19_owned PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        f"-DW19_ROOT={ROOT}", "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON",
                        "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_BUILD_CONTROL=ON",
                        "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={sdk}",
                        "-DCANVAS_SKIA_SDK_VARIANT=release", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=OFF",
                        "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF",
                        "-DCMAKE_BUILD_TYPE=Release"], check=True)
        if args.configure_only:
            return
        subprocess.run(["cmake", "--build", str(build), "--target", "w19_owned", "-j", "2"], check=True)
        subprocess.run([str(build / "w19_owned")], check=True)


if __name__ == "__main__":
    main()
