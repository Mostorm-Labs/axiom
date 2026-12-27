#!/usr/bin/env python3
"""Legacy builder check: archived source, test, declaration and locked dependencies."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]

REFERENCE = "ae407328739a11989951639707ef6bfe61dbcdda"
LEGACY = "3caa90f4cd2ba7eaefde9f2e3522dfd1552b2019"


def main():
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-first-builder-", dir=output) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        subprocess.run(["git", "archive", "-o", str(archive),
                        "8334070e88824514d90ac5b8bdcc6a489eec8f29",
                        "runtime/interaction/src/first_component_intent.hpp"], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        subprocess.run(["git", "archive", "-o", str(archive), LEGACY,
                        "runtime/interaction/src/first_component_builder.cpp",
                        "verification/w18-components/first_component_builder_test.cpp"], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        sys.path.insert(0, str(source))
        from tools.semantic.cmake_consumer import consumer_cmake_arguments
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(source / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--lock", str(source / "semantic-sdk.lock.json")], cwd=ROOT, text=True))
        environment = facts["environment"]
        semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                                  Path(environment["AXIOM_PROTOC"]))
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w18_first_builder "${PROJECT_SOURCE_DIR}/verification/w18-components/first_component_builder_test.cpp" "${PROJECT_SOURCE_DIR}/runtime/interaction/src/first_component_builder.cpp")
target_include_directories(w18_first_builder PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src" "${PROJECT_SOURCE_DIR}/runtime/interaction/src")
target_link_libraries(w18_first_builder PRIVATE canvas_runtime_semantic)
target_compile_features(w18_first_builder PRIVATE cxx_std_20)
target_compile_options(w18_first_builder PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW18_ROOT={ROOT}",
                        "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_SEMANTIC=ON",
                        "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                        "-DCMAKE_BUILD_TYPE=Release", *semantic_args], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_first_builder", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_first_builder")], check=True)


if __name__ == "__main__":
    main()
