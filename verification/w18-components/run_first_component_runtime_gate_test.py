#!/usr/bin/env python3
"""Check a real production-builder candidate against the integrated Runtime gate."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.semantic.cmake_consumer import consumer_cmake_arguments

SHARED = "49f1c08a34b8e9a2db94156ceb0689ab0d0d9d45"
DEFAULT_DEPS = (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps"))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--deps-root", default=DEFAULT_DEPS)
    args = parser.parse_args()
    deps = Path(args.deps_root).resolve(strict=True)
    sdk = (deps / "skia-sdk/macos-arm64-metal/release").resolve(strict=True)
    json_source = (deps / "nlohmann-json").resolve(strict=True)
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-first-runtime-gate-", dir=output) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), SHARED], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        lock = json.loads((source / "r1-full-skia-sdk.lock.json").read_text())
        expected = lock["targets"]["macos-arm64-metal"]["variants"]["release"]["sdk_id"]
        if json.loads((sdk / "manifest.json").read_text()).get("sdk_id") != expected:
            raise SystemExit("installed Skia SDK differs from the exact shared lock")
        revision = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
        expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
        if revision != expected:
            raise SystemExit("offline nlohmann-json differs from the exact shared lock")
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(ROOT / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--lock", str(source / "semantic-sdk.lock.json")], cwd=ROOT, text=True))
        environment = facts["environment"]
        semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                                  Path(environment["AXIOM_PROTOC"]))
        (source / ".deps").mkdir(exist_ok=True)
        (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w18_first_runtime_gate "${W18_ROOT}/verification/w18-components/first_component_runtime_gate_test.cpp")
target_include_directories(w18_first_runtime_gate PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src" "${PROJECT_SOURCE_DIR}/runtime/interaction/src")
target_link_libraries(w18_first_runtime_gate PRIVATE canvas_runtime_composition)
target_compile_features(w18_first_runtime_gate PRIVATE cxx_std_20)
target_compile_options(w18_first_runtime_gate PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW18_ROOT={ROOT}",
                        "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_BUILD_SEMANTIC=ON",
                        "-DCANVAS_BUILD_CONTROL=ON", "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON",
                        f"-DCANVAS_SKIA_SDK_ROOT={sdk}", "-DCANVAS_SKIA_SDK_VARIANT=release",
                        "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                        "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DCMAKE_BUILD_TYPE=Release", *semantic_args], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_first_runtime_gate", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_first_runtime_gate")], check=True)


if __name__ == "__main__":
    main()
