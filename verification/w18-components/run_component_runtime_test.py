#!/usr/bin/env python3
"""Test-only injected graph read through the real Runtime at a locked Git object."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
sys.dont_write_bytecode = True
import stage_component_target

ROOT = Path(__file__).resolve().parents[2]
SHARED = "0b28fbd16373a52c538bc57532bafa98dcb07fb9"
DEFAULT_DEPS = (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps"))
sys.path.insert(0, str(ROOT))
from tools.semantic.cmake_consumer import consumer_cmake_arguments


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--deps-root", default=DEFAULT_DEPS)
    args = parser.parse_args()
    deps = Path(args.deps_root).resolve(strict=True)
    sdk = (deps / "skia-sdk/macos-arm64-metal/release").resolve(strict=True)
    json_source = (deps / "nlohmann-json").resolve(strict=True)
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-real-owner-", dir=out) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), SHARED], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        stage_component_target.stage(ROOT, source, archive)
        lock = json.loads((source / "r1-full-skia-sdk.lock.json").read_text())
        manifest = json.loads((sdk / "manifest.json").read_text())
        expected = lock["targets"]["macos-arm64-metal"]["variants"]["release"]["sdk_id"]
        if manifest.get("sdk_id") != expected:
            raise SystemExit("installed Skia SDK does not match the exact shared lock")
        revision = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
        expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
        if revision != expected:
            raise SystemExit("offline nlohmann-json does not match the exact shared lock")
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(ROOT / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--lock", str(source / "semantic-sdk.lock.json")], cwd=ROOT, text=True))
        environment = facts["environment"]
        semantic_arguments = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                                       Path(environment["AXIOM_PROTOC"]))
        (source / ".deps").mkdir(exist_ok=True)
        (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w18_real_owner
  "${W18_ROOT}/verification/w18-components/component_property_runtime_test.cpp"
  "${W18_ROOT}/runtime/semantic/src/component_property_owner.cpp"
  "${W18_ROOT}/runtime/semantic/src/component_property_resolution.cpp")
target_include_directories(w18_real_owner PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/include"
  "${W18_ROOT}/runtime/semantic/include" "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w18_real_owner PRIVATE canvas_runtime_composition)
target_compile_features(w18_real_owner PRIVATE cxx_std_20)
target_compile_options(w18_real_owner PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        f"-DW18_ROOT={ROOT}", "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON",
                        "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_BUILD_CONTROL=ON",
                        "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={sdk}",
                        "-DCANVAS_SKIA_SDK_VARIANT=release", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                        "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF",
                        "-DCMAKE_BUILD_TYPE=Release", *semantic_arguments], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_real_owner", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_real_owner")], check=True)


if __name__ == "__main__":
    main()
