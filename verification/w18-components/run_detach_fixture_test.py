#!/usr/bin/env python3
"""Build a real shared Semantic fixture in this worktree's disposable output."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SHARED = "0a3a9932980e5e2e2d17d143e96b17d2b5c71585"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w18-detach-fixture-", dir=out) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), SHARED], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''\nadd_executable(w18_detach_fixture "${W18_ROOT}/verification/w18-components/detach_fixture_test.cpp")
target_include_directories(w18_detach_fixture PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w18_detach_fixture PRIVATE canvas_runtime_semantic)
target_compile_features(w18_detach_fixture PRIVATE cxx_std_20)
target_compile_options(w18_detach_fixture PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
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
        subprocess.run(["cmake", "--build", str(build), "--target", "w18_detach_fixture", "-j", "2"], check=True)
        subprocess.run([str(build / "w18_detach_fixture")], check=True)


if __name__ == "__main__":
    main()
