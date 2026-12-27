#!/usr/bin/env python3
"""Stage the pinned shared and W18 sources for the isolated pure test.

Run only after the coordinator grants the local build window. This does not
exercise a Runtime owner, SDK, admission, persistence, or the shared read fence.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
SHARED = "552a8f07bb857513d2e2897c93122fb0f82b2ca5"
W18 = "9a568285461a4b3021b01bea7af31a2d81638b03"


def archive(commit, directory, archive_path, *paths):
    subprocess.run(["git", "archive", "-o", str(archive_path), commit, *paths], cwd=ROOT, check=True)
    subprocess.run(["tar", "-xf", str(archive_path), "-C", str(directory)], check=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-instance-colors-", dir=output) as temporary:
        work = Path(temporary)
        source, w18 = work / "source", work / "w18"
        source.mkdir()
        w18.mkdir()
        archive(SHARED, source, work / "shared.tar")
        archive(W18, w18, work / "w18.tar",
                "runtime/semantic/include/canvas/semantic/component_expansion_candidate.hpp",
                "runtime/semantic/src/component_expansion_candidate.cpp",
                "runtime/semantic/src/component_expansion_after_audit.hpp",
                "verification/w18-components/detach_fixture.hpp")
        for relative in ("runtime/semantic/include/canvas/semantic/component_expansion_candidate.hpp",
                         "runtime/semantic/src/component_expansion_candidate.cpp",
                         "runtime/semantic/src/component_expansion_after_audit.hpp"):
            shutil.copyfile(w18 / relative, source / relative)
        semantic_cmake = source / "runtime/semantic/CMakeLists.txt"
        content = semantic_cmake.read_text()
        anchor = "    src/change_set.cpp\n"
        registration = "    src/component_expansion_candidate.cpp\n"
        if content.count(anchor) != 1 or registration in content:
            raise SystemExit("Unexpected semantic expansion target registration")
        semantic_cmake.write_text(content.replace(anchor, anchor + registration, 1))
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w19_instance_colors
  "${W19_ROOT}/runtime/interaction/tests/document_variable_instance_colors_test.cpp"
  "${W19_ROOT}/runtime/interaction/src/document_variable_instance_colors.cpp"
  "${W19_ROOT}/runtime/interaction/src/document_variable_resolution.cpp")
target_include_directories(w19_instance_colors PRIVATE
  "${PROJECT_SOURCE_DIR}/runtime/semantic/include" "${W18_ROOT}/runtime/semantic/include"
  "${W18_ROOT}/verification/w18-components")
target_link_libraries(w19_instance_colors PRIVATE canvas_runtime_semantic)
target_compile_features(w19_instance_colors PRIVATE cxx_std_20)
target_compile_options(w19_instance_colors PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
''')
        build = work / "build"
        configure = ["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                     f"-DW19_ROOT={ROOT}", f"-DW18_ROOT={w18}", "-DBUILD_TESTING=OFF",
                     "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=OFF",
                     "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", "-DCMAKE_BUILD_TYPE=Debug"]
        if args.sanitize:
            configure.extend(["-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer",
                              "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"])
        print(f"Pure preflight: shared={SHARED} W18={W18}; no owner or audited read", flush=True)
        subprocess.run(configure, check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w19_instance_colors", "-j", "2"], check=True)
        subprocess.run([str(build / "w19_instance_colors")], check=True)


if __name__ == "__main__":
    main()
