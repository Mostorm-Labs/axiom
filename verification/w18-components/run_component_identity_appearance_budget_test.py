#!/usr/bin/env python3
"""Isolated W18 appearance candidate check against the exact combined Git object."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.semantic.cmake_consumer import consumer_cmake_arguments

REFERENCE = "ae407328739a11989951639707ef6bfe61dbcdda"


def main():
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-appearance-budget-", dir=output) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(ROOT / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--lock", str(source / "semantic-sdk.lock.json")], cwd=ROOT, text=True))
        environment = facts["environment"]
        semantic_args = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                                  Path(environment["AXIOM_PROTOC"]))
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w18_appearance_budget "${W18_ROOT}/verification/w18-components/component_identity_appearance_budget_test.cpp")
target_include_directories(w18_appearance_budget PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w18_appearance_budget PRIVATE canvas_runtime_semantic)
target_compile_features(w18_appearance_budget PRIVATE cxx_std_20)
target_compile_options(w18_appearance_budget PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW18_ROOT={ROOT}",
                        "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_SEMANTIC=ON",
                        "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                        "-DCMAKE_BUILD_TYPE=Release", *semantic_args], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_appearance_budget", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_appearance_budget")], check=True)


if __name__ == "__main__":
    main()
