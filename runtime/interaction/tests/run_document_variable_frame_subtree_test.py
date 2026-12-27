#!/usr/bin/env python3
"""Stage exact shared and W18 candidates, then test W19 Frame spacing.

Do not run until the coordinator grants the local build window. Design state
is test-injected; this is neither an admitted design edit nor an SDK test.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
SHARED = "552a8f07bb857513d2e2897c93122fb0f82b2ca5"
W18 = "9a568285461a4b3021b01bea7af31a2d81638b03"
W18_VERIFICATION = "9a568285461a4b3021b01bea7af31a2d81638b03"
W18_STAGED_SHARED = "0b28fbd16373a52c538bc57532bafa98dcb07fb9"
W18_REGISTRATION = "7d54b4c6756788bf8a82770337c5950fa1dacf74"
DEFAULT_DEPS = (__import__("os").environ.get("AXIOM_SHARED_DEPS", ".deps"))


def checked_insert(path, anchor, addition):
    content = path.read_text()
    if content.count(anchor) != 1 or addition.strip() in content:
        raise SystemExit(f"Unexpected target registration in {path}")
    path.write_text(content.replace(anchor, anchor + addition, 1))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--shared", default=SHARED, help="exact shared commit")
    parser.add_argument("--w18", default=W18, help="exact W18 commit with registered expansion")
    parser.add_argument("--w18-verification", default=W18_VERIFICATION, help="exact W18 verification commit")
    parser.add_argument("--deps-root", default=DEFAULT_DEPS)
    args = parser.parse_args()
    for candidate in (args.shared, args.w18, args.w18_verification):
        actual = subprocess.check_output(["git", "rev-parse", "--verify", f"{candidate}^{{commit}}"],
                                         cwd=ROOT, text=True).strip()
        if candidate != actual:
            raise SystemExit("Specify exact full commit IDs for shared and W18")
    subprocess.run(["git", "merge-base", "--is-ancestor", args.w18, args.w18_verification], cwd=ROOT, check=True)
    subprocess.run(["git", "merge-base", "--is-ancestor", W18_REGISTRATION, args.w18], cwd=ROOT, check=True)
    subprocess.run(["git", "diff", "--quiet", W18_REGISTRATION, args.w18, "--", "runtime/semantic/CMakeLists.txt"], cwd=ROOT, check=True)
    subprocess.run(["git", "diff", "--quiet", args.w18, args.w18_verification, "--",
                    "runtime/semantic/CMakeLists.txt", "runtime/semantic/src/component_expansion_candidate.cpp",
                    "runtime/semantic/src/component_expansion_after_audit.hpp",
                    "runtime/semantic/include/canvas/semantic/component_expansion_candidate.hpp"], cwd=ROOT, check=True)
    deps = Path(args.deps_root).resolve(strict=True)
    sdk = (deps / "skia-sdk/macos-arm64-metal/release").resolve(strict=True)
    json_source = (deps / "nlohmann-json").resolve(strict=True)
    output = ROOT / "out"
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="w19-frame-spacing-", dir=output) as temporary:
        work = Path(temporary)
        source, w18 = work / "source", work / "w18"
        source.mkdir()
        w18.mkdir()
        archive = work / "source.tar"
        subprocess.run(["git", "archive", "-o", str(archive), args.shared], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(source)], check=True)
        for lock_name in ("semantic-sdk.lock.json", "r1-full-skia-sdk.lock.json", "deps.lock.json"):
            w18_lock = subprocess.check_output(["git", "show", f"{args.w18_verification}:{lock_name}"], cwd=ROOT)
            if w18_lock != (source / lock_name).read_bytes():
                raise SystemExit(f"Shared and W18 verification locks differ: {lock_name}")
        subprocess.run(["git", "archive", "-o", str(archive), args.w18,
                        "runtime/semantic/include/canvas/semantic/component_expansion_candidate.hpp",
                        "runtime/semantic/src/component_expansion_candidate.cpp",
                        "runtime/semantic/src/component_expansion_after_audit.hpp",
                        "runtime/semantic/CMakeLists.txt", "verification/w18-components/detach_fixture.hpp"],
                       cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", str(archive), "-C", str(w18)], check=True)
        w18_cmake = (w18 / "runtime/semantic/CMakeLists.txt").read_text()
        if "    src/component_expansion_candidate.cpp\n" not in w18_cmake:
            raise SystemExit("W18 candidate does not register expansion in its semantic target")
        for relative in ("runtime/semantic/include/canvas/semantic/component_expansion_candidate.hpp",
                         "runtime/semantic/src/component_expansion_candidate.cpp",
                         "runtime/semantic/src/component_expansion_after_audit.hpp",
                         "verification/w18-components/detach_fixture.hpp"):
            destination = source / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(w18 / relative, destination)
        checked_insert(source / "runtime/semantic/CMakeLists.txt", "    src/change_set.cpp\n",
                       "    src/component_expansion_candidate.cpp\n")

        # Copy the W19 implementation into the staged owner targets, rather
        # than compiling either W19 or W18 implementation into the test.
        w19_files = ("document_variable_resolution.hpp", "document_variable_resolution.cpp",
                     "document_variable_instance_colors.hpp", "document_variable_instance_colors.cpp",
                     "document_variable_instance_colors_owner.hpp", "document_variable_instance_colors_owner.cpp",
                     "document_variable_frame_values.hpp", "document_variable_frame_values.cpp",
                     "document_variable_frame_subtree.hpp", "document_variable_frame_subtree.cpp",
                     "document_variable_frame_subtree_owner.hpp", "document_variable_frame_subtree_owner.cpp")
        for name in w19_files:
            shutil.copyfile(ROOT / "runtime/interaction/src" / name, source / "runtime/interaction/src" / name)
        local_cmake = (ROOT / "runtime/interaction/CMakeLists.txt").read_text()
        for registration in ("src/document_variable_resolution.cpp",
                             "target_sources(canvas_runtime_interaction PRIVATE src/document_variable_instance_colors.cpp)",
                             "target_sources(canvas_runtime_editor PRIVATE src/document_variable_instance_colors_owner.cpp)",
                             "target_sources(canvas_runtime_interaction PRIVATE src/document_variable_frame_values.cpp src/document_variable_frame_subtree.cpp)",
                             "target_sources(canvas_runtime_editor PRIVATE src/document_variable_frame_subtree_owner.cpp)"):
            if registration not in local_cmake:
                raise SystemExit(f"W19 target registration missing: {registration}")
        interaction_cmake = source / "runtime/interaction/CMakeLists.txt"
        checked_insert(interaction_cmake, "add_library(canvas_runtime_interaction STATIC\n",
                       "    src/document_variable_resolution.cpp\n")
        checked_insert(interaction_cmake, "target_sources(canvas_runtime_interaction PRIVATE src/viewport_constraints.cpp)\n",
                       "target_sources(canvas_runtime_interaction PRIVATE src/document_variable_instance_colors.cpp)\n")
        checked_insert(interaction_cmake, "    src/brush_commit_adapter.cpp)\n",
                       "target_sources(canvas_runtime_editor PRIVATE src/document_variable_instance_colors_owner.cpp)\n")
        checked_insert(interaction_cmake, "target_sources(canvas_runtime_interaction PRIVATE src/document_variable_instance_colors.cpp)\n",
                       "target_sources(canvas_runtime_interaction PRIVATE src/document_variable_frame_values.cpp src/document_variable_frame_subtree.cpp)\n")
        checked_insert(interaction_cmake, "target_sources(canvas_runtime_editor PRIVATE src/document_variable_instance_colors_owner.cpp)\n",
                       "target_sources(canvas_runtime_editor PRIVATE src/document_variable_frame_subtree_owner.cpp)\n")

        lock = json.loads((source / "r1-full-skia-sdk.lock.json").read_text())
        manifest = json.loads((sdk / "manifest.json").read_text())
        expected = lock["targets"]["macos-arm64-metal"]["variants"]["release"]["sdk_id"]
        if manifest.get("sdk_id") != expected:
            raise SystemExit("Installed Skia SDK does not match the shared lock")
        revision = subprocess.check_output(["git", "-C", str(json_source), "rev-parse", "HEAD"], text=True).strip()
        expected = json.loads((source / "deps.lock.json").read_text())["dependencies"]["nlohmann_json"]["commit"]
        if revision != expected:
            raise SystemExit("Offline nlohmann-json does not match the shared lock")
        # Match W18 9a568285: resolve the target Semantic runtime and host
        # protoc offline from the shared candidate's lock, without rebuilding.
        child_env = os.environ.copy()
        child_env["PYTHONDONTWRITEBYTECODE"] = "1"
        facts = json.loads(subprocess.check_output(
            [sys.executable, str(source / "tools/setup_build_environment.py"), "--semantic", "--offline",
             "--target", "native", "--lock", str(source / "semantic-sdk.lock.json")],
            cwd=source, env=child_env, text=True))
        sys.path.insert(0, str(source))
        from tools.semantic.cmake_consumer import consumer_cmake_arguments
        environment = facts["environment"]
        semantic_arguments = consumer_cmake_arguments(Path(environment["AXIOM_SEMANTIC_RUNTIME_ROOT"]),
                                                        Path(environment["AXIOM_PROTOC"]))
        (source / ".deps").mkdir(exist_ok=True)
        (source / ".deps/nlohmann-json").symlink_to(json_source, target_is_directory=True)
        with (source / "CMakeLists.txt").open("a") as cmake:
            cmake.write('''
add_executable(w19_frame_values "${W19_ROOT}/runtime/interaction/tests/document_variable_frame_subtree_test.cpp")
target_link_libraries(w19_frame_values PRIVATE canvas_runtime_interaction)
target_compile_features(w19_frame_values PRIVATE cxx_std_20)
target_compile_options(w19_frame_values PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
add_executable(w19_frame_owner "${W19_ROOT}/runtime/interaction/tests/document_variable_frame_subtree_runtime_test.cpp")
target_include_directories(w19_frame_owner PRIVATE "${PROJECT_SOURCE_DIR}/runtime/semantic/src")
target_link_libraries(w19_frame_owner PRIVATE canvas_runtime_editor)
target_compile_features(w19_frame_owner PRIVATE cxx_std_20)
target_compile_options(w19_frame_owner PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic -Werror)
''')
        print(f"W19={subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()} "
              f"shared={args.shared} W18-registration={W18_REGISTRATION} W18-implementation={args.w18} "
              f"W18-staging={args.w18_verification}", flush=True)
        if args.w18_verification == W18_VERIFICATION:
            print(f"W18 staging declares shared={W18_STAGED_SHARED}; this run uses shared={args.shared}", flush=True)
        print(f"Semantic release={facts['semantic']['releaseTag']} set={facts['semantic']['releaseSetId']} "
              f"runtime={environment['AXIOM_SEMANTIC_RUNTIME_ROOT']} protoc={environment['AXIOM_PROTOC']} "
              f"Skia={manifest['sdk_id']}", flush=True)
        build = work / "build"
        subprocess.run(["cmake", "-S", str(source), "-B", str(build), "-G", "Ninja", f"-DW19_ROOT={ROOT}",
                        "-DBUILD_TESTING=OFF", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_BUILD_SEMANTIC=ON",
                        "-DCANVAS_BUILD_CONTROL=ON", "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON",
                        f"-DCANVAS_SKIA_SDK_ROOT={sdk}", "-DCANVAS_SKIA_SDK_VARIANT=release",
                        "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DAXIOM_ENABLE_NEARHUB_IMPORT=OFF",
                        "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DCMAKE_BUILD_TYPE=Release",
                        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *semantic_arguments], check=True)
        subprocess.run(["cmake", "--build", str(build), "--target", "w19_frame_values", "w19_frame_owner", "-j", "2"], check=True)
        commands = json.loads((build / "compile_commands.json").read_text())
        expansion = [entry for entry in commands if Path(entry["file"]).name == "component_expansion_candidate.cpp"]
        if len(expansion) != 1 or Path(expansion[0]["file"]).resolve() != (source / "runtime/semantic/src/component_expansion_candidate.cpp").resolve():
            raise SystemExit("Component expansion was not compiled exactly once in the staged semantic target")
        link_commands = subprocess.check_output(["ninja", "-C", str(build), "-t", "commands", "w19_frame_owner"], text=True)
        link = link_commands.splitlines()[-1]
        if not all(name in link for name in ("libcanvas_runtime_editor.a", "libcanvas_runtime_interaction.a", "libcanvas_runtime_semantic.a")):
            raise SystemExit("Owner test did not link the editor, interaction and semantic production libraries")
        print("Verified one semantic expansion compilation and production library links", flush=True)
        subprocess.run([str(build / "w19_frame_values")], check=True)
        subprocess.run([str(build / "w19_frame_owner")], check=True)


if __name__ == "__main__":
    main()
