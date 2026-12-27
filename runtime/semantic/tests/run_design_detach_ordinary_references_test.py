#!/usr/bin/env python3
"""Build against the pinned shared Semantic source in a disposable local tree."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = "0a3a9932980e5e2e2d17d143e96b17d2b5c71585"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-ordinary-detach-", dir=out) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        fixture = source / "verification/w18-components/detach_fixture.hpp"
        fixture.parent.mkdir(parents=True, exist_ok=True)
        with fixture.open("wb") as output:
            subprocess.run(["git", "show", "8673b2cfda36e1f5df785b1f2ad685ff8edd41e8:verification/w18-components/detach_fixture.hpp"], cwd=ROOT, stdout=output, check=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''\nadd_executable(w19_ordinary_detach
 "${W19_ROOT}/runtime/semantic/src/design_detach_ordinary_references.cpp"
 "${W19_ROOT}/runtime/semantic/tests/design_detach_ordinary_references_test.cpp")
target_include_directories(w19_ordinary_detach PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src" "${PROJECT_SOURCE_DIR}")
target_link_libraries(w19_ordinary_detach PRIVATE canvas_runtime_semantic)
target_compile_features(w19_ordinary_detach PRIVATE cxx_std_20)
target_compile_options(w19_ordinary_detach PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
''')
        build = work / "build"
        configure = ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                     f"-DW19_ROOT={ROOT}", "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_SEMANTIC=ON",
                     "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                     "-DCMAKE_BUILD_TYPE=Debug"]
        if args.sanitize:
            configure.extend(["-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer",
                              "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"])
        subprocess.run(configure, check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w19_ordinary_detach", "-j", "2"], check=True)
        subprocess.run([str(build / "w19_ordinary_detach")], check=True)


if __name__ == "__main__":
    main()
