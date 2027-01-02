"""Extra PR checks on existing producers and their installed consumers.

Only fixed executors are callable. Never interpret a changed path as a command.
"""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import xml.etree.ElementTree as ET

from tools.ci import checked_ctest, g5, g5_modes, render_routes, targets

OUT = Path("out")
PYTHON = sys.executable
RUNTIME = {
    "g5-linux": g5.CPU,
    "gestures": {"G4GestureArbiter": "axiom_gesture_arbiter_tests",
                 "G4MultiContactCoordinator": "axiom_multi_contact_coordinator_tests",
                 "G4ViewportGesture": "axiom_viewport_gesture_tests",
                 "G46BViewportConstraints": "axiom_g46_viewport_constraints_tests"},
    "transforms": {"G4TransformSession": "axiom_transform_session_tests",
                   "G46TransformHandleDrag": "axiom_transform_handle_drag_tests",
                   "G4EraserSession": "axiom_eraser_session_tests"},
    "selection": {"G4SelectionSession": "axiom_selection_session_tests",
                  "G4EditorHistory": "axiom_editor_history_tests"},
    "input": {"G4InputRouter": "axiom_input_router_tests"},
    "control": {"DUIM1Control": "axiom_dui_m1_control_tests"},
}


def run(*args, **kwargs):
    print("+", *args, flush=True)
    return subprocess.run([str(arg) for arg in args], check=True, **kwargs)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path):
    return json.loads(path.read_bytes())


def compiled(directory, source):
    # A configured but unbuilt translation unit is not evidence.
    paths = [line.split("\t")[3] for line in (directory / ".ninja_log").read_text().splitlines()
             if line.count("\t") >= 4]
    require(any(p.endswith("/" + source + ".o") and (directory / p).is_file()
                and (directory / p).stat().st_size for p in paths),
            f"missing object for {source} in {directory}")


def ctests(directory, tests):
    require(tests, "empty target CTest selection")
    report = directory.resolve() / "pr-targets.xml"
    report.unlink(missing_ok=True)
    run("cmake", "--build", directory, "--parallel", "3", "--target", *sorted(set(tests.values())))
    command = ["ctest", "--test-dir", str(directory), "-R", "^(" + "|".join(map(re.escape, tests)) + ")$"]
    names = checked_ctest.discover(command, set(tests), len(tests), drivers=tests,
                                   arguments=g5_modes.arguments(directory, tests))
    require(names == set(tests), "unexpected CTest selection")
    run(*command, "--no-tests=error", "--output-on-failure", "--output-junit", report)
    checked_ctest.verify(names, report)


def node_failure(report):
    # Raw TAP can include pairing codes, project bytes and child stderr.
    # Keep the failing test number, source locations and safe scalar diagnostics.
    details = []
    for line in report.splitlines():
        field = re.fullmatch(
            r"  ((?:code|error): '(?:ERR_[A-Z_]{1,40}|ENOENT|HOST_FAILED|INVALID_CONFIG|SDK_INCOMPATIBLE)'"
            r"|(?:expected|actual): (?:true|false|null|undefined|-?[0-9]{1,5})"
            r"|operator: '(?:ok|strictEqual|notStrictEqual|deepStrictEqual|match|rejects)')", line)
        match = field or re.match(r"(not ok [0-9]{1,6})\b", line) or re.search(
            r"/([a-zA-Z0-9_.-]{1,72}\.mjs:[0-9]{1,7}:[0-9]{1,7})\b", line)
        if match and match[1] not in details:
            details.append(match[1])
            if len(details) == 24:
                break
    return ", ".join(details) or "no TAP failure details"


def node_tests(*paths, env=None):
    try:
        result = run("node", "--test", "--test-reporter=tap", *paths, env=env,
                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace")
    except subprocess.CalledProcessError as error:
        report = (error.stdout or "") + "\n" + (error.stderr or "")
        print("Node test failure:", node_failure(report), file=sys.stderr, flush=True)
        raise
    require(re.search(r"^# pass [1-9]\d*$", result.stdout, re.M)
            and all(re.findall(rf"^# {key} (\d+)$", result.stdout, re.M) == ["0"]
                    for key in ("skipped", "fail", "cancelled", "todo")), "skipped or empty Node test")
    print(result.stdout)


def linux(tasks):
    passed = set()
    if "embed-assets" in tasks:
        # The same resource generator also supplies the qualification fonts.
        # Check its original binary API independently of the new shader mode.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = root / "fixture.bin"
            data.write_bytes(bytes(range(256)))
            run(PYTHON, "runtime/render/tools/embed_binary.py", root / "font.hpp", "kG47LatinFont", data)
            code = root / "font.cpp"
            code.write_text('#include "font.hpp"\nstatic_assert(kG47LatinFontSize == 256);\n'
                            'int main(){for(int i=0;i<256;++i) if(kG47LatinFont[i]!=i) return 1;}\n')
            run(os.environ.get("CXX", "c++"), "-std=c++20", code, "-o", root / "font")
            run(root / "font")
        passed.add("embed-assets")
    if "project-node" in tasks:
        node_tests("verification/w6-project/project-bundle.test.mjs",
                   "verification/w6-project/project-files.test.mjs")
        passed.add("project-node")
    if {"commands", "command-contract", "cli-posix"} & set(tasks):
        run(PYTHON, "tools/command-contract/generate.py", "--check")
    if "cli-posix" in tasks:
        require(sys.platform == "linux", "CLI selector requires Linux")
        result = run(PYTHON, "verification/native-mcp-c3/test_selector.py", "-v",
                     stderr=subprocess.PIPE, text=True)
        require(re.search(r"^Ran [2-9]\d* tests? in ", result.stderr, re.M)
                and result.stderr.rstrip().endswith("OK"), "Missing or skipped POSIX selector checks")
        passed.add("cli-posix")
    if {"commands", "command-contract"} & set(tasks):
        run("npx", "--yes", "--ignore-scripts", "--package", "typescript@5.9.3", "--",
            "tsc", "--noEmit", "--strict", "--target", "es2022", "--module", "nodenext",
            "--moduleResolution", "nodenext", "verification/command-contract/types.ts")
        passed.update({"commands", "command-contract"} & set(tasks))
    for task in set(tasks) & RUNTIME.keys():
        require(RUNTIME[task], "empty runtime CTest selection for " + task)
    if "g5-linux" in tasks:
        g5_modes.require_suite("linux", RUNTIME["g5-linux"])
    tests = {name: target for task in tasks for name, target in RUNTIME.get(task, {}).items()}
    if tests:
        from tools.semantic.cmake_consumer import consumer_cmake_arguments
        directory = OUT / "pr-runtime"
        directory.mkdir(parents=True, exist_ok=True)
        facts = directory / "facts.json"
        run(PYTHON, "tools/setup_build_environment.py", "--core", "--semantic", "--status",
            "--facts-output", facts)
        run(PYTHON, "tools/setup_build_environment.py", "--semantic", "--offline", "--status")
        sdk = read(facts)["environment"]
        run("cmake", "-S", ".", "-B", directory, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug",
            "-DBUILD_TESTING=ON", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
            "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=OFF", "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=OFF",
            *consumer_cmake_arguments(Path(sdk["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(sdk["AXIOM_PROTOC"])))
        ctests(directory, tests)
        for path, (module, _, _) in targets.PRIVATE.items():
            if module in RUNTIME and module in tasks:
                compiled(directory, Path(path).name)
        if "selection" in tasks:
            # The selection lane also exercises the editor history consumer.
            compiled(directory, "editor_history.cpp")
        passed.update(set(tasks) & RUNTIME.keys())
    return passed


def webgl():
    build = OUT / "ci-build-web"
    cache = (build / "CMakeCache.txt").read_text()
    for option in ("AXIOM_BUILD_JS_SDK", "CANVAS_RENDER_ENABLE_SKIA_HEADLESS"):
        require(re.search("^" + option + r":\w+=ON$", cache, re.M), "missing " + option)
    require("Emscripten.cmake" in cache, "not an Emscripten build")
    compiled(build, "webgl_surface_backend.cpp")
    observation = read(build / "js-browser.json")
    result = observation["result"]
    require(observation["exitCode"] == 0 and result["status"] == "PASS"
            and {"actual WebGL loss extension", "context restore preserves canonical objects"}
            <= set(result["results"]), "missing Chrome WebGL context loss and restoration")


def protocol():
    # Run the checked-in browser consumer against the installed tarball, not src.
    root = OUT / "protocol-consumer"
    for name in ("browser-test.html", "protobuf-wrapper.mjs"):
        shutil.copy2(Path("sdk/protocol") / name, root / name)
    shutil.copytree(OUT / "protocol-fixtures", root / "fixtures")
    handler = partial(SimpleHTTPRequestHandler, directory=str(root))
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, tempfile.TemporaryDirectory() as profile:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            result = run("google-chrome", "--headless", "--disable-gpu", "--user-data-dir=" + profile,
                         "--dump-dom", "--virtual-time-budget=30000",
                         f"http://127.0.0.1:{server.server_port}/browser-test.html",
                         stdout=subprocess.PIPE, text=True, timeout=90)
            require('<pre id="result">PASS: 20 kinds, uint64, unknown retention, per-reader policy</pre>'
                    in result.stdout, "installed protocol browser round trip failed")
        finally:
            server.shutdown()


def specs(adapter):
    inputs = Path("sdk/react-native/src/specs")
    names = {p.name for p in inputs.glob("*.ts")}
    require({"NativeAxiom.ts", "AxiomCanvasViewNativeComponent.ts"} <= names
            and names == {p.name for p in (adapter / "src/specs").glob("*.ts")}
            and all((inputs / name).read_bytes() == (adapter / "src/specs" / name).read_bytes()
                    for name in names), "missing or stale installed RN specification")


def native_link(source):
    """Use the installed native headers, import library, DLL and assets, not the parallel Windows facade."""
    from tools.release.native_package import validate_install
    from tools.release.version_identity import read_identity
    install = (OUT / "p1-native-install").resolve(strict=True)
    validate_install(install, "windows-x64", read_identity(Path.cwd())["version"], source["merge"])
    compiler = ("cl.exe", "/nologo", "/std:c++20", "/MT", "/Od", "/I" + str(install / "include"))
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        # Use the consumer's exact preprocessor environment. The installed
        # header also declares Android-only ink entry points behind an #if.
        (work / "surface.cpp").write_text('#include <axiom/native.h>\n', encoding="utf-8")
        header = run(*compiler, "/EP", "surface.cpp", cwd=work,
                     stdout=subprocess.PIPE, text=True, errors="replace").stdout
        calls = set(re.findall(r"\b(axiom_native_\w+)\s*\(", header))
        common = {line.removeprefix("_") for line in Path("sdk/native/exports.txt").read_text().splitlines()}
        require({"axiom_native_initialize", "axiom_native_attach", "axiom_native_frame",
                 "axiom_native_create", "axiom_native_call", "axiom_native_input"} <= common <= calls,
                "missing native import surface")
        shutil.copyfile(install / "bin/axiom.dll", work / "axiom.dll")
        refs = "".join(f"auto volatile use_{name} = &{name};\n" for name in sorted(calls))
        (work / "probe.cpp").write_text('#include <axiom/native.h>\n#include <cstring>\n' + refs + """
static_assert(sizeof(void*) == 8 && AXIOM_NATIVE_ABI_VERSION == 1);
int main(int argc, char** argv) {
    if (argc != 2 || axiom_native_initialize(nullptr, 1) != AXIOM_NATIVE_INVALID_ARGUMENT) return 1;
    return axiom_native_initialize(argv[1], std::strlen(argv[1])) != AXIOM_NATIVE_OK;
}
""", encoding="utf-8")
        run(*compiler, "probe.cpp", install / "lib/axiom.lib", "/link", "/MACHINE:X64", "/OPT:NOREF", cwd=work)
        imports = run("dumpbin.exe", "/imports", "probe.exe", cwd=work,
                      stdout=subprocess.PIPE, text=True, errors="replace").stdout
        require(calls <= set(re.findall(r"\baxiom_native_\w+\b", imports)), "incomplete linked native API imports")
        run(work / "probe.exe", install / "assets", cwd=work)
        print(f"Linked {len(calls)} native imports and initialized the installed native DLL")


def rnw():
    host = Path("demos/react-native/hosts/windows")
    # Installation is checked by prepare.py. Require generated RNW bindings
    # and both linker products in this fresh hosted checkout.
    installed = host / "node_modules/@mostorm/axiom-react-native-windows"
    specs(installed)
    require((installed / "native/windows/bin/axiom.dll").is_file(), "missing installed DLL")
    for name in ("AxiomCanvasView.g.h", "AxiomSelectionPopup.g.h", "MostormAxiom.dll", "AxiomRNPhysical.exe"):
        require(any(p.is_file() and p.stat().st_size > 0 for p in host.rglob(name)),
                "missing RNW generated or linked file: " + name)


def rn_host(platform, installs):
    # Create isolated local-development copies for the existing closed-world
    # Demo preparation path. Never stamp or alter the native CI evidence.
    from tools.release.build_native_sdk import finish_install
    args = []
    for target, source in installs.items():
        dest = OUT / "pr-demo" / target
        shutil.copytree(source, dest, symlinks=True)
        finish_install(target, dest, True, False)
        args.extend(["--native-install", dest])
    run(PYTHON, "demos/react-native/prepare.py", platform, *args)
    host = Path("demos/react-native/hosts") / platform
    adapter = host / ("node_modules/@mostorm/axiom-react-native-" + platform)
    specs(adapter)
    if platform == "android":
        run("bash", "gradlew", "--no-daemon", ":app:compileDebugKotlin",
            "-PreactNativeArchitectures=arm64-v8a,x86_64", cwd=host / "android")
        require(any((adapter / "android/build").rglob("NativeAxiomSpec.java")), "missing Android codegen")
        require(any((adapter / "android/build").rglob("AxiomNativeModule.class")), "missing Android bridge")
    else:
        directory = host / platform
        sdk = "iphonesimulator" if platform == "ios" else "macosx"
        run("xcodebuild", "-workspace", "AxiomSdkConsumer.xcworkspace", "-scheme", "AxiomSdkConsumer",
            "-sdk", sdk, "-configuration", "Debug", "-derivedDataPath", "pr-build", "ARCHS=arm64",
            "CODE_SIGNING_ALLOWED=NO", "CODE_SIGNING_REQUIRED=NO", "build", cwd=directory)
        require(any((directory / "pr-build").rglob("AxiomNative.o")), "missing compiled RN Apple bridge")


def mac_cli():
    # macOS and Windows remain required. Only the Mac producer is shared.
    sdk = (OUT / "headless-sdk").resolve()
    if os.environ["HEADLESS"] != "true":
        from tools.ci.headless_native import prepare
        prepare(OUT, os.environ)
    require((sdk / "lib/axiom.framework/axiom").is_file(), "missing installed CLI framework")
    run("cmake", "-S", "tools/axiom-cli", "-B", "out/cli", "-DAXIOM_NATIVE_SDK=" + str(sdk),
        "-DAXIOM_JSON_INCLUDE_DIR=" + str(Path(".deps/nlohmann-json/single_include").resolve()),
        "-DBUILD_TESTING=ON")
    run("cmake", "--build", "out/cli", "--config", "Release", "--parallel", "3")
    report = OUT / "cli/pr-tests.xml"
    report.unlink(missing_ok=True)
    # Only the two Python-only POSIX checks move. Keep registration,
    # native binaries, libc++, real subprocess clients and framework linkage.
    delegated = {"mcp_backend_selector", "command_contract_generated"}
    manifest = json.loads(run("ctest", "--test-dir", "out/cli", "-C", "Release", "--show-only=json-v1",
                              stdout=subprocess.PIPE, text=True).stdout)
    registered = [t for t in manifest["tests"] if t["name"] in delegated]
    require(len(registered) == len(delegated) and {t["name"] for t in registered} == delegated
            and all(not any(p["name"] == "DISABLED" and p["value"] for p in t["properties"]) for t in registered),
            "Missing delegated CLI registrations")
    run("ctest", "--test-dir", "out/cli", "-C", "Release", "--output-on-failure", "--no-tests=error",
        "-E", "^(mcp_backend_selector|command_contract_generated)$", "--output-junit", report.resolve())
    cases = list(ET.parse(report).iter("testcase"))
    expected = set("live_registry live_frames live_handshake shared shared_proxy supervisor shared_registry "
                   "shared_websocket shared_tools process core render_session stdio_protocol draft_files "
                   "mcp_backend_selector live_loopback shared_product command_contract_types "
                   "command_contract_generated command_contract_vectors mcp_clients mcp_file_connection cli".split())
    require(expected - delegated <= {case.get("name") for case in cases} and all(
        case.get("status") in ("run", "passed") and not list(case.iter("skipped")) for case in cases),
        "Missing or skipped Mac CLI consumer")
    # The tracked command-contract vectors run in CTest. A checkout providing
    # the additional W11 package must supply both of its comparisons.
    if not Path("verification/w11-contracts").exists():
        return
    if os.environ["HEADLESS"] != "true":
        run("npm", "ci", "--ignore-scripts", cwd="packages/axiom-mcp")
        run("npm", "run", "build", cwd="packages/axiom-mcp")
    env = dict(os.environ, DYLD_FRAMEWORK_PATH=str(sdk / "lib"))
    run(PYTHON, "verification/w11-contracts/compare.py", "out/cli/axiom",
        "packages/axiom-mcp/dist/server.js", env=env)
    run(PYTHON, "verification/w11-contracts/file_outcome_test.py", env=env)


def materials(build):
    commands = run("ninja", "-C", build, "-t", "commands", "axiom_ink_v2_material_tests",
                   stdout=subprocess.PIPE, text=True).stdout
    sources = targets.git("ls-files", "-z", "--", "runtime/ink/*.sksl").decode().split("\0")[:-1]
    require(sources and all(str(Path(path).resolve()) in commands for path in sources),
            "unregistered SkSL source in the actual material build graph")


def mac(tasks):
    build = OUT / "ci-native-build-macos-arm64"
    passed = set()
    tests = {}
    apple = {"apple-build", "apple-runtime"} & set(tasks)
    if apple:
        platforms = ["macos-arm64", "ios-arm64"]
        if "apple-build" in apple:
            platforms.append("ios-simulator-arm64")
        for target in platforms:
            compiled(OUT / ("ci-native-build-" + target), "metal_surface.mm")
    if {"metal", "apple-host"} & set(tasks):
        tests["SDKAppleHost"] = "axiom_apple_host_tests"
    if "native-abi" in tasks:
        tests.update(SDKNativeCConsumer="axiom_native_c_tests", SDKNativeHeadless="axiom_native_headless_tests")
        library = OUT / "ci-native-install-macos-arm64/lib/axiom.framework/axiom"
        symbols = run("nm", "-gjU", library, stdout=subprocess.PIPE, text=True).stdout.splitlines()
        exports = Path("sdk/native/exports.txt").read_text().splitlines()
        require(exports and set(exports) == {s for s in symbols if s.startswith("_axiom_native_")},
                "C ABI export mismatch")
    if "materials" in tasks:
        for material in ("marker", "chalk", "crayon", "drywet", "watercolor-wash", "pencil-grain"):
            tests["InkV2Material-" + material] = "axiom_ink_v2_material_tests"
    if "ink-work" in tasks:
        tests["InkV2Work"] = "axiom_ink_v2_work_tests"
    if {"materials", "ink-work"} & set(tasks):
        tests["InkV2RetinaPreview"] = "axiom_ink_v2_work_tests"
    render = set(tasks) & render_routes.TESTS.keys()
    for task in sorted(render):
        tests.update(render_routes.TESTS[task])
    if tests or apple:
        # Keep the installed copy and evidence unchanged. Reuse the locked
        # SDK paths and toolchain in the current Mac Ninja configuration.
        include = Path("tools/ci/render_checks.cmake").resolve()
        run("cmake", "-S", ".", "-B", build, "-DBUILD_TESTING=ON", "-DCANVAS_RENDER_BUILD_TESTS=ON",
            *(["-DCMAKE_PROJECT_INCLUDE=" + str(include)] if render or "ink-work" in tasks else []))
        if "materials" in tasks:
            materials(build)
        if apple and "SDKAppleHost" not in tests:
            run("cmake", "--build", build, "--parallel", "3", "--target", "axiom_apple_host_tests")
        if tests:
            ctests(build, tests)
        passed.update(render)
        passed.update(set(tasks) & {"apple-build", "apple-runtime", "apple-host", "metal",
                                    "native-abi", "materials", "ink-work"})
    consumers = set(tasks) & targets.mac_consumers.ALL
    if consumers:
        from tools.ci import mac_schedule
        verified = mac_schedule.verify("headless", os.environ)
        require(consumers == set(verified), "Wrong installed suite evidence")
        passed.update(verified)
    if "cli-mac" in tasks or "project-cli" in tasks:
        mac_cli()
        if "cli-mac" in tasks:
            passed.add("cli-mac")
    managed = {"managed-session", "managed-web"} & set(tasks)
    if managed or {"project-roundtrip", "project-cli"} & set(tasks):
        sdk = Path("packages/axiom-mcp/node_modules/@mostorm/axiom").resolve(strict=True)
        native = (OUT / "headless-sdk").resolve(strict=True)
        sample = Path("verification/w6-project/fixtures/axis-web.axiom").resolve(strict=True)
        env = dict(os.environ, AXIOM_W6_WEB_SDK=str(sdk), AXIOM_W6_NATIVE_SDK=str(native),
                   AXIOM_W6_PROJECT_SAMPLE=str(sample))
        if "project-cli" in tasks:
            binary = str((OUT / "cli/axiom").resolve(strict=True))
            env.update(AXIOM_W6_CLI=binary, AXIOM_W9_CLI=binary, AXIOM_W9_NATIVE_SDK=str(native),
                       DYLD_FRAMEWORK_PATH=str(native / "lib"))
            node_tests("verification/w6-project/managed-cli.test.mjs",
                       "verification/w9-agent-skills/project.test.mjs",
                       "packages/axiom-mcp/test/cli-project.test.mjs", env=env)
            passed.add("project-cli")
        if "project-roundtrip" in tasks:
            node_tests("verification/w6-project/browser-roundtrip.test.mjs", env=env)
        if "project-roundtrip" in tasks or managed:
            node_tests("packages/axiom-mcp/test/managed-web.test.mjs", env=env)
            passed.update(managed)
        if "project-roundtrip" in tasks:
            packet = (OUT / "mcp-sdk/browser.axiom").resolve(strict=True)
            node_tests("verification/w6-project/web-demo.test.mjs", env=dict(env, AXIOM_W6_IMPORT=str(packet)))
            passed.add("project-roundtrip")
    hosts = {"rn-apple", "rn-ios", "rn-macos"} & set(tasks)
    for platform, names in (("ios", ("ios-arm64", "ios-simulator-arm64")),
                            ("macos", ("macos-arm64",))):
        if "rn-apple" in hosts or "rn-" + platform in hosts:
            rn_host(platform, {name: OUT / ("ci-native-install-" + name) for name in names})
    passed.update(hosts)
    return passed


def android_install(target, directory, source):
    from tools.ci.pr_mac import files
    data = read(directory / f"ci-native-evidence-{target}.json")
    root = directory / ("ci-native-install-" + target)
    require(data["target"] == target and data["source_revision"] == source["merge"]
            and data["format"] == "axiom-ci-native-verification-v1"
            and data["run_id"] == source["run"] and 0 < int(data["run_attempt"]) <= source["attempt"]
            and data["qualification"] == "NOT_QUALIFIED" and data["files"]
            and not any(p.is_symlink() for p in root.rglob("*")) and data["files"] == files(root),
            "missing, changed or unrelated Android SDK " + target)
    return root


def android_build(tasks, source):
    sdk = Path(os.environ["ANDROID_HOME"])
    ndk = sdk / "ndk/27.2.12479018"
    tools = sdk / "cmake/3.30.5/bin"
    stage = Path(os.environ["PR_JNI_STAGE"])
    root = (OUT / "pr-android").resolve()
    targets_expected = ("android-arm64-v8a", "android-x86_64")
    expected = {name for target in targets_expected for name in (
        f"ci-native-evidence-{target}.json", f"ci-native-install-{target}")}
    require(not stage.is_symlink() and not any(p.is_symlink() for p in stage.rglob("*"))
            and {p.name for p in stage.iterdir()} == expected, "Unexpected Android inputs")
    for target in targets_expected:
        android_install(target, stage, source)
    shutil.copytree(stage, root)
    installs = {}
    for abi, machine in (("arm64-v8a", "AArch64"), ("x86_64", "X86-64")):
        target = "android-" + abi
        src = android_install(target, root, source)
        installs[target] = src
        # sdk/android consumes lib/<ABI>/, while the direct native install is flat.
        prefix = root / "sdk"
        dest = prefix / "lib" / abi
        dest.mkdir(parents=True)
        runtime = dest / "libaxiom.so"
        shutil.copy2(src / "lib/libaxiom.so", runtime)
        header = src / "include/axiom/native.h"
        require(header.read_bytes() == Path("sdk/native/include/axiom/native.h").read_bytes(),
                "stale Android native header")
        if not (prefix / "include").exists():
            shutil.copytree(src / "include", prefix / "include")
        build = root / ("build-" + abi)
        run(tools / "cmake", "-S", "sdk/android", "-B", build, "-G", "Ninja",
            "-DCMAKE_MAKE_PROGRAM=" + str(tools / "ninja"), "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_TOOLCHAIN_FILE=" + str(ndk / "build/cmake/android.toolchain.cmake"),
            "-DANDROID_ABI=" + abi, "-DANDROID_PLATFORM=android-26", "-DANDROID_STL=c++_static",
            "-DAXIOM_NATIVE_SDK_ROOT=" + str(prefix))
        run(tools / "cmake", "--build", build, "--target", "axiom_android_jni")
        jni = build / "libaxiom_android_jni.so"
        for lib in (runtime, jni):
            run(PYTHON, "verification/tools/check_android_16kb_elf.py", lib)
            require(machine in run("readelf", "-h", lib, stdout=subprocess.PIPE, text=True).stdout,
                    "wrong Android ABI " + abi)
        exports = run("readelf", "--dyn-syms", "-W", jni, stdout=subprocess.PIPE, text=True).stdout
        for name in ("AxiomAndroidBridge_initializeRuntime", "AxiomAndroidBridge_call",
                     "AxiomCanvasView_attach", "AxiomCanvasView_detach"):
            require(re.search(r"\bJava_dev_mostorm_axiom_" + name + r"\b", exports), "missing JNI " + name)
    if "rn-android" in tasks:
        rn_host("android", installs)
    probe = root / "AxiomAndroidBridge.java"
    probe.write_text("""package dev.mostorm.axiom;
public final class AxiomAndroidBridge {
    private native int initializeRuntime();
    public static void main(String[] args) {
        System.load(args[0] + "/libaxiom.so");
        System.load(args[0] + "/libaxiom_android_jni.so");
        if (new AxiomAndroidBridge().initializeRuntime() != 0) throw new AssertionError();
        System.out.println("AXIOM_JNI_OK");
    }
}
""")
    run("javac", "--release", "8", probe)
    run(sdk / "build-tools/35.0.0/d8", "--min-api", "26", "--output", root / "probe.jar",
        probe.with_suffix(".class"))
    (root / "build.json").write_text(json.dumps(dict(source=source, abis=sorted(installs),
                                                    rn="rn-android" in tasks)))


def emulator():
    root = OUT / "pr-android"
    remote = "/data/local/tmp/axiom-pr-jni"
    run("adb", "shell", "mkdir", "-p", remote)
    for path in (root / "probe.jar", root / "sdk/lib/x86_64/libaxiom.so",
                 root / "build-x86_64/libaxiom_android_jni.so"):
        run("adb", "push", path, remote + "/")
    run("adb", "shell", "chmod", "444", remote + "/probe.jar")
    result = run("adb", "shell", "dalvikvm", "-cp", remote + "/probe.jar",
                 "dev.mostorm.axiom.AxiomAndroidBridge", remote, stdout=subprocess.PIPE, text=True)
    require("AXIOM_JNI_OK" in result.stdout.splitlines(), "emulator did not initialize product JNI")
    (root / "probe.json").write_text(json.dumps(targets.identity(os.environ)))


def main(executor):
    if executor == "g5_apple":
        # The protected release checkout has no PR_TARGETS or PR receipt.
        ctests(g5.configure("darwin"), g5_modes.require_suite("apple", g5.APPLE))
        return
    source = targets.identity(os.environ)
    tasks = json.loads(os.environ["PR_TARGETS"])
    if executor == "android-native":
        target = os.environ["TARGET"]
        require("jni" in tasks and target in ("android-arm64-v8a", "android-x86_64"),
                "unexpected Android producer")
        compiled(OUT / ("ci-native-build-" + target), "android_surface.cpp")
        return
    if executor == "android-build":
        android_build(targets.subset("android_adapter", tasks), source)
        return
    if executor == "emulator":
        emulator()
        return
    selected = targets.subset(executor, tasks)
    require(selected, "empty target executor")
    if executor == "target_linux":
        passed = linux(selected)
    elif executor == "g5_windows":
        ctests(g5.configure("win32"), g5_modes.require_suite("windows", g5.HEADLESS))
        passed = {"g5-windows"}
    elif executor == "mac":
        passed = mac(selected)
    elif executor == "android_adapter":
        require(read(OUT / "pr-android/probe.json") == source, "missing current emulator evidence")
        build = read(OUT / "pr-android/build.json")
        require(build["source"] == source and build["abis"] == ["android-arm64-v8a", "android-x86_64"],
                "missing current two-ABI build evidence")
        passed = {"jni", "rn-android"} if build["rn"] is True else {"jni"}
    elif executor == "sdk":
        passed = set()
        if "webgl" in selected:
            webgl()
            passed.add("webgl")
        if "web-races" in selected:
            require(os.environ.get("RACES") == "success", "Missing installed Linux Web race tests")
            passed.add("web-races")
    elif executor == "protocol_package":
        protocol()
        passed = {"protocol"}
    elif executor == "windows_native":
        native_link(source)
        passed = {"windows-link"}
    elif executor == "rnw":
        passed = set()
        if "native-link" in selected:
            native_link(source)
            passed.add("native-link")
        if "rnw-link" in selected:
            rnw()
            passed.add("rnw-link")
    else:
        raise ValueError("unknown PR executor")
    require(sorted(passed) == selected, "executor did not run all selected checks")
    print(f"{executor} passed {', '.join(sorted(passed))}")
    targets.emit("target_proof", dict(source, executor=executor, passed=sorted(passed)), os.environ)


if __name__ == "__main__":
    main(sys.argv[1])
