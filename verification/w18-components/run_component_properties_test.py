#!/usr/bin/env python3
"""Isolated test of W18 properties against the exact shared Git object."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
sys.dont_write_bytecode = True
import stage_component_target

ROOT = Path(__file__).resolve().parents[2]
SHARED = "0b28fbd16373a52c538bc57532bafa98dcb07fb9"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-component-properties-", dir=output) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), SHARED], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        stage_component_target.stage(ROOT, source, archive)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w18_properties
  "${W18_ROOT}/verification/w18-components/component_property_resolution_test.cpp"
  "${W18_ROOT}/runtime/semantic/src/component_property_resolution.cpp")
target_include_directories(w18_properties PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/include" "${W18_ROOT}/runtime/semantic/include" "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w18_properties PRIVATE canvas_runtime_semantic)
target_compile_features(w18_properties PRIVATE cxx_std_20)
target_compile_options(w18_properties PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
file(GLOB W18_RUNTIME_INCLUDES "${PROJECT_SOURCE_DIR}/runtime/*/include")
add_library(w18_owner_compile OBJECT "${W18_ROOT}/runtime/semantic/src/component_property_owner.cpp")
target_include_directories(w18_owner_compile PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/include" "${W18_ROOT}/runtime/semantic/include" ${W18_RUNTIME_INCLUDES})
target_link_libraries(w18_owner_compile PRIVATE canvas_runtime_semantic)
target_compile_features(w18_owner_compile PRIVATE cxx_std_20)
target_compile_options(w18_owner_compile PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_executable(w18_owner_fixture
  "${W18_ROOT}/verification/w18-components/component_property_owner_test.cpp"
  "${W18_ROOT}/runtime/semantic/src/component_property_owner.cpp"
  "${W18_ROOT}/runtime/semantic/src/component_property_resolution.cpp")
target_include_directories(w18_owner_fixture PRIVATE "${W18_ROOT}/verification/w18-components/owner_fixture/include"
  "${PROJECT_SOURCE_DIR}/runtime/semantic/include" "${W18_ROOT}/runtime/semantic/include" "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w18_owner_fixture PRIVATE canvas_runtime_semantic)
target_compile_features(w18_owner_fixture PRIVATE cxx_std_20)
target_compile_options(w18_owner_fixture PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
''')
        build = work / "build"
        configure = ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                     f"-DW18_ROOT={ROOT}", "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_SEMANTIC=ON",
                     "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                     "-DCMAKE_BUILD_TYPE=Debug"]
        if args.sanitize:
            configure.extend(["-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer",
                              "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"])
        subprocess.run(configure, check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_properties", "w18_owner_compile", "w18_owner_fixture", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_properties")], check=True)
        subprocess.run([str(build / "w18_owner_fixture")], check=True)


if __name__ == "__main__":
    main()
