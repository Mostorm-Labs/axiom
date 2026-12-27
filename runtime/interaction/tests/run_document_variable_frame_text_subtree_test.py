#!/usr/bin/env python3
"""Stage b58 integration and test W19 mixed Frame/text classification.

Only run in the coordinator-granted build window. This executable constructs semantic input locally; it is not an audited owner read.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
INTEGRATION = "b58e8ea568385117fcea5ac5ca1e6ef4c0c0a146"
DEPS = Path((__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps")))
FONT_HASHES = {
    "Roboto-Regular.ttf": "466989fd178ca6ed13641893b7003e5d6ec36e42c2a816dee71f87b775ea097f",
    "NotoSansCJK-VF-subset.otf.ttc": "e7f71fc8aec139bb21cc541067eabb162b87aeeac0ccfcb3c835a20d0cee340a",
}


def main():
    sdk = (DEPS / "skia-sdk/macos-arm64-metal/release").resolve(strict=True)
    json_source = (DEPS / "nlohmann-json").resolve(strict=True)
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-frame-text-", dir=output) as temp:
        work = Path(temp)
        source = work / "source"
        source.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), INTEGRATION], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        for name in ("document_variable_frame_text_subtree.cpp", "document_variable_frame_text_subtree.hpp",
                     "document_variable_value_error.hpp", "document_variable_text_style_projection.hpp"):
            shutil.copyfile(ROOT / "runtime/interaction/src" / name, source / "runtime/interaction/src" / name)
        for name in ("document_variable_frame_text_subtree_test.cpp", "document_variable_frame_subtree_fixture.hpp"):
            shutil.copyfile(ROOT / "runtime/interaction/tests" / name, source / "runtime/interaction/tests" / name)
        lock = json.loads((source / "r1-full-skia-sdk.lock.json").read_text())
        manifest = json.loads((sdk / "manifest.json").read_text())
        if manifest.get("sdk_id") != lock["targets"]["macos-arm64-metal"]["variants"]["release"]["sdk_id"]:
            raise SystemExit("Skia SDK differs from integration lock")
        for name, digest in FONT_HASHES.items():
            if hashlib.sha256((sdk / "resources/fonts" / name).read_bytes()).hexdigest() != digest:
                raise SystemExit(f"Font fixture differs from expected hash: {name}")
        revision = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
        if revision != json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]:
            raise SystemExit("Offline nlohmann-json differs from integration lock")
        env = os.environ.copy()
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(source / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--target", "native", "--lock", str(source / "semantic-sdk.lock.json")], cwd=source, env=env, text=True))
        sys.path.insert(0, str(source))
        from tools.semantic.cmake_consumer import consumer_cmake_arguments
        environment = facts["environment"]
        arguments = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(environment["AXIOM_PROTOC"]))
        (source / ".deps").mkdir(exist_ok=True)
        (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
target_sources(canvas_runtime_interaction PRIVATE "${PROJECT_SOURCE_DIR}/runtime/interaction/src/document_variable_frame_text_subtree.cpp")
add_executable(w19_frame_text_subtree runtime/interaction/tests/document_variable_frame_text_subtree_test.cpp)
target_link_libraries(w19_frame_text_subtree PRIVATE canvas_runtime_interaction)
target_compile_features(w19_frame_text_subtree PRIVATE cxx_std_20)
target_compile_options(w19_frame_text_subtree PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        print(f"integration={INTEGRATION} W19={subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()}", flush=True)
        print(f"Semantic={facts['semantic']['releaseTag']} protoc={environment['AXIOM_PROTOC']} Skia={manifest['sdk_id']}", flush=True)
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", "-DBUILD_TESTING=OFF",
                        "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_BUILD_CONTROL=ON",
                        "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON", f"-DCANVAS_SKIA_SDK_ROOT={sdk}",
                        "-DCANVAS_SKIA_SDK_VARIANT=release", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
                        "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF", "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF",
                        "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *arguments], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w19_frame_text_subtree", "-j", "2"], check=True)
        commands = json.loads((build / "compile_commands.json").read_text())
        actual = [item for item in commands if Path(item["file"]).name == "document_variable_frame_text_subtree.cpp"]
        if len(actual) != 1 or "canvas_runtime_interaction.dir" not in actual[0]["command"]:
            raise SystemExit("W19 Frame/text classifier must be compiled once by the interaction target")
        for target in ("w19_frame_text_subtree",):
            links = subprocess.check_output(["ninja", "-C", str(build), "-t", "commands", target], text=True)
            if "libcanvas_runtime_interaction.a" not in links.splitlines()[-1]:
                raise SystemExit(f"{target} did not link the interaction library")
            print(f"Running {target}; semantic inputs are test-created", flush=True)
            subprocess.run([str(build / target)], check=True)


if __name__ == "__main__":
    main()
