#!/usr/bin/env python3
"""Test W18's candidate via the registered production interaction target."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]

REFERENCE = "8c92e167585f43f1df4ea11b0b3d6f3776386f7e"
REFERENCE_TREE = "edaf16fdb4b4fc688b4cfc623f0cf1467c4f9c30"
INPUT_BLOBS = {
    "runtime/interaction/src/first_component_builder.cpp": "c2465a8520bfd6e8c189d17356a30f389a3ad812",
    "runtime/interaction/src/undoable_command.cpp": "2d961419870a41ccd03a8ac3a66380558db5770d",
    "runtime/semantic/src/design_identity_preflight.cpp": "deb8efb84a193bfcd3b08e07ddf2b614f07e3dd0",
    "verification/w18-components/first_component_styled_builder_test.cpp": "a0ad831b99c13f627c5a4876c0bc797653bfbf8b",
}
JSON_DEPS = Path((__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps") + '/nlohmann-json'))


def main():
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-styled-builder-", dir=output) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        tree = subprocess.check_output(["git", "rev-parse", f"{REFERENCE}^{{tree}}"], cwd=ROOT, text=True).strip()
        if tree != REFERENCE_TREE:
            raise SystemExit("unexpected integration tree")
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        print(f"Integration commit {REFERENCE}, tree {tree}", flush=True)
        for path, expected_blob in INPUT_BLOBS.items():
            actual_blob = subprocess.check_output(
                ["git", "hash-object", "--no-filters", str(source / path)], cwd=ROOT, text=True).strip()
            if actual_blob != expected_blob:
                raise SystemExit(f"unexpected archived source: {path}")
            print(f"Input {path}: {actual_blob}", flush=True)
        sys.path.insert(0, str(source))
        from tools.semantic.cmake_consumer import consumer_cmake_arguments
        json_source = JSON_DEPS.resolve(strict=True)
        expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
        actual = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
        if actual != expected:
            raise SystemExit("offline nlohmann-json differs from the exact integration lock")
        (source / ".deps").mkdir(exist_ok=True)
        (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(source / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--lock", str(source / "semantic-sdk.lock.json")], cwd=ROOT, text=True))
        env = facts["environment"]
        semantic_args = consumer_cmake_arguments(Path(env["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(env["AXIOM_PROTOC"]))
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w18_styled_builder "${PROJECT_SOURCE_DIR}/verification/w18-components/first_component_styled_builder_test.cpp")
target_include_directories(w18_styled_builder PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/src" "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w18_styled_builder PRIVATE canvas_runtime_interaction)
target_compile_features(w18_styled_builder PRIVATE cxx_std_20)
target_compile_options(w18_styled_builder PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                        "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_BUILD_CONTROL=ON",
                        "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                        "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                        "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DCMAKE_BUILD_TYPE=Release", *semantic_args], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_styled_builder", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_styled_builder")], check=True)


if __name__ == "__main__":
    main()
