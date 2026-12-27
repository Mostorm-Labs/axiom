#!/usr/bin/env python3
"""Build against the pinned shared Semantic source in a disposable local tree."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = "ae979b95e6c163b791788d5eae2cf206ee34cdf0"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    out = ROOT / "out"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-detach-ref-", dir=out) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), REFERENCE], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''\nadd_executable(w19_detach_ref
 "${W19_ROOT}/runtime/semantic/src/design_detach_reference_consumer.cpp"
 "${W19_ROOT}/runtime/semantic/tests/design_detach_reference_consumer_test.cpp")
target_include_directories(w19_detach_ref PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w19_detach_ref PRIVATE canvas_runtime_semantic)
target_compile_features(w19_detach_ref PRIVATE cxx_std_20)
target_compile_options(w19_detach_ref PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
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
        subprocess.run(["cmake", "--build", str(build), "--target", "w19_detach_ref", "-j", "2"], check=True)
        subprocess.run([str(build / "w19_detach_ref")], check=True)


if __name__ == "__main__":
    main()
