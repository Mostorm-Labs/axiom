#!/usr/bin/env python3
"""Build isolated codec regressions against the exact shared candidate.

Run only while holding the coordinator's build lock. W18's independent source
is taken from its Git object, never from another worktree.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root))
from tools.setup_build_environment import setup_environment
from tools.semantic.cmake_consumer import consumer_cmake_arguments

shared = "bea7b075580a5a065b5cff45277818463c5b0f76"
w18 = "3c5e1f7b73b119029b68527e029a1e63bf32218b"
facts = setup_environment(core=False, semantic=True, target="native", offline=True)
env = facts["environment"]
out = root / "out"
out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="w17-codec-", dir=out) as temporary:
    work = Path(temporary)
    source = work / "source"
    source.mkdir()
    archive = work / "source.tar"
    subprocess.run(["git", "archive", "-o", str(archive), shared], cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    w18_source = work / "component_codec_regression.cpp"
    with w18_source.open("wb") as handle:
        subprocess.run(["git", "show", f"{w18}:verification/w18-components/component_codec_regression.cpp"],
                       cwd=root, check=True, stdout=handle)
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''
add_executable(w17_codec "${W17_ROOT}/runtime/interaction/tests/frame_design_codec_roundtrip_test.cpp"
    "${W17_ROOT}/runtime/interaction/src/frame_layout.cpp")
target_include_directories(w17_codec PRIVATE "${W17_ROOT}/runtime/interaction/include")
target_link_libraries(w17_codec PRIVATE canvas_runtime_semantic)
add_executable(w18_codec "${W18_SOURCE}")
target_link_libraries(w18_codec PRIVATE canvas_runtime_semantic)
''')
    build = work / "build"
    arguments = consumer_cmake_arguments(Path(env["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(env["AXIOM_PROTOC"]))
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja",
                    f"-DW17_ROOT={root}", f"-DW18_SOURCE={w18_source}", "-DCMAKE_BUILD_TYPE=Release",
                    "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                    "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", *arguments], check=True)
    for target in ("w17_codec", "w18_codec"):
        subprocess.run(["cmake", "--build", str(build), "--target", target, "-j", "2"], check=True)
        subprocess.run([str(build / target)], check=True)
print("W17 and W18 isolated codec regressions passed")
