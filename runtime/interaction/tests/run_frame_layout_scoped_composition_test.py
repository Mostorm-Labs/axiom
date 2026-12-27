#!/usr/bin/env python3
"""Isolated real Composition smoke with locked read-only local dependencies."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
reference = "5bf192d94de3fbe02d7794eac4dc74b7cc334d95"
text_revision = "d77f481573c06783cf0c898735277b1f6345c74f"
deps = Path(os.environ.get("AXIOM_W17_DEPS", (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps")))).resolve(strict=True)
sdk = deps / "skia-sdk/macos-arm64-metal/release"
subprocess.run(["python3", "tools/skia/fetch.py", "--profile", "tools/skia/profiles/r1-full-v1.json", "--lock", "r1-full-skia-sdk.lock.json",
                "--target", "macos-arm64-metal", "--variant", "release", "--install-root", str(deps / "skia-sdk"), "--offline"], cwd=root, check=True)
for name, expected in [("Roboto-Regular.ttf", "466989fd178ca6ed13641893b7003e5d6ec36e42c2a816dee71f87b775ea097f"),
                       ("NotoSansCJK-VF-subset.otf.ttc", "e7f71fc8aec139bb21cc541067eabb162b87aeeac0ccfcb3c835a20d0cee340a")]:
    if hashlib.sha256((sdk / "resources/fonts" / name).read_bytes()).hexdigest() != expected:
        raise SystemExit(f"locked font mismatch: {name}")
json_source = (deps / "nlohmann-json").resolve(strict=True)
expected_revision = json.loads((root / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
if subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip() != expected_revision:
    raise SystemExit("nlohmann-json revision mismatch")
out = root / "out"; out.mkdir(exist_ok=True)
work = Path(tempfile.mkdtemp(prefix="w17-composition-", dir=out))
try:
    source = work / "source"; source.mkdir(); archive = work / "source.tar"
    subprocess.run(["git", "archive", "-o", str(archive), reference], cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    subprocess.run(["git", "archive", "-o", str(archive), text_revision, "runtime/text/include", "runtime/text/src"], cwd=root, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
    (source / ".deps").mkdir(exist_ok=True)
    (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
    with (source / "CMakeLists.txt").open("a") as cmake:
        cmake.write('''\nadd_executable(w17_owned
 "${W17_ROOT}/runtime/interaction/tests/frame_layout_scoped_composition_test.cpp"
 "${W17_ROOT}/runtime/interaction/src/frame_layout_scoped_text.cpp")
target_sources(canvas_runtime_text PRIVATE "${W17_ROOT}/runtime/text/src/scoped_font_observation.cpp")
target_include_directories(canvas_runtime_text BEFORE PRIVATE "${W17_ROOT}/runtime/text/include")
target_include_directories(w17_owned BEFORE PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/include" "${W17_ROOT}/runtime/interaction/include" "${W17_ROOT}/runtime/text/include")
target_link_libraries(w17_owned PRIVATE canvas_runtime_composition)
target_compile_definitions(w17_owned PRIVATE AXIOM_RUNTIME_QUALIFICATION=1 W17_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/Roboto-Regular.ttf" W17_CJK_FONT_PATH="${CANVAS_SKIA_SDK_ROOT}/resources/fonts/NotoSansCJK-VF-subset.otf.ttc")
target_compile_options(w17_owned PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
    build = work / "build"
    subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW17_ROOT={root}",
                    "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_BUILD_CONTROL=ON",
                    "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={sdk}", "-DCANVAS_SKIA_SDK_VARIANT=release",
                    "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=OFF", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                    "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DCMAKE_BUILD_TYPE=Release"], check=True)
    subprocess.run(["cmake", "--build", str(build), "--target", "w17_owned", "-j", "2"], check=True)
    subprocess.run([str(build / "w17_owned")], check=True)
except BaseException:
    print(f"Isolated build retained for diagnosis: {work}", flush=True)
    raise
else:
    shutil.rmtree(work)
print(f"Real Composition scoped text passed against {reference}")
