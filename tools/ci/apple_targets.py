"""Host and SDK edges for the PR-only Apple bundle. Never use these for release."""
import re

DESKTOP = "macos-arm64"
DEVICE = "ios-arm64"
SIM = "ios-simulator-arm64"
IOS = {DEVICE, SIM}
ADAPTER = "adapter"
ALL = {DESKTOP, DEVICE, SIM, ADAPTER}
TOOLCHAINS = {"cmake/ios.toolchain.cmake": DEVICE, "cmake/ios-simulator.toolchain.cmake": SIM}
HOSTS = "demos/react-native/hosts/"
REFERENCE = "verification/native/platform/apple/"
PRIVATE = {
    "verification/sdk_controller/apple_host_test.mm":
        ("apple-host", "sdk/native/CMakeLists.txt", "add_test(NAME SDKAppleHost COMMAND axiom_apple_host_tests)"),
    **{path: ("ios-toolchain", "CMakePresets.json", path) for path in TOOLCHAINS},
    **{REFERENCE + path: ("apple-reference", REFERENCE + "CMakeLists.txt", path)
       for path in ("src/apple_harness_adapter.cpp", "src/apple_input_bridge.cpp", "src/apple_profile.cpp",
                    "src/apple_surface_host.mm", "tests/apple_harness_adapter_test.cpp")},
}
for platform, paths in (
        ("ios", ["AxiomDemoFiles.mm", "AxiomDemoGlass.mm", "ios/AxiomSdkConsumer/AppDelegate.swift",
                 "ios/AxiomSdkConsumer/LaunchScreen.storyboard"]),
        ("macos", ["macos/AxiomSdkConsumer/AppDelegate.swift"])):
    root = HOSTS + platform + "/"
    for path in paths:
        section = "Resources" if path.endswith("storyboard") else "Sources"
        PRIVATE[root + path] = ("rn-" + platform, root + platform + "/AxiomSdkConsumer.xcodeproj/project.pbxproj",
                                path.split("/")[-1] + " in " + section)


def simple_toolchain(path, content):
    # Only a closed set of literal settings. Imports, new options or platform
    # changes invalidate the proof, even inside an apparent CMake comment.
    sysroot = "iphoneos" if TOOLCHAINS[path] == DEVICE else "iphonesimulator"
    arch = 'set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)'
    lines = ["set(CMAKE_SYSTEM_NAME iOS)", f'set(CMAKE_OSX_SYSROOT {sysroot} CACHE STRING "" FORCE)']
    deployment = 'set(CMAKE_OSX_DEPLOYMENT_TARGET 17.0 CACHE STRING "" FORCE)'
    if sysroot == "iphoneos":
        lines.extend([arch, deployment])
    else:
        lines.extend([deployment, "if(NOT DEFINED CMAKE_OSX_ARCHITECTURES)", arch, "endif()"])
    code = [line.strip() for line in content.decode("utf-8", "replace").splitlines()
            if line.strip() and not re.match(r"^\s*#(?!\[)", line)]
    return any(code == lines + [f'set(CMAKE_XCODE_ATTRIBUTE_ONLY_ACTIVE_ARCH {value} CACHE STRING "" FORCE)']
               for value in ("YES", "NO"))


def legacy(selected, simulator):
    result = {DESKTOP} if {"macos", "headless"} & set(selected) else set()
    if "apple" in selected:
        result.update((DEVICE, ADAPTER))
        if simulator:
            result.add(SIM)
    return result


def minimum(tasks):
    roles = set()
    if {"rn-apple", "rn-ios", "apple-build", "metal"} & set(tasks):
        roles.update(IOS)
    if "apple-runtime" in tasks:
        roles.add(DEVICE)
    return roles


def ordinary_sources(git, refs, reasons):
    """The old path-only exception is insufficient for moves and conditional code."""
    base, ancestor, head, merge = refs
    for item in reasons:
        if "apple" not in item["candidate"]:
            continue
        path = item["path"]
        if not path.endswith((".cc", ".cpp")) or any(
                not git("ls-tree", ref, "--", path).startswith(b"100644 blob ") for ref in set(refs)):
            return False
        for before, after in {(ancestor, head), (base, merge)}:
            diff = git("diff", "--no-ext-diff", "--no-textconv", "-U0", before, after, "--", path)
            if (b"Binary files" in diff or b"\n@@" not in diff or
                    re.search(rb'(?im)^[-+](?:\s*#|.*(?:TARGET_OS_|__APPLE__|__IPHONE|__ENVIRONMENT_|'
                              rb'__builtin_available|extern\s+"C"|@available|simulator|metal))',
                              diff.split(b"\n@@", 1)[-1])):
                return False
    return True


def plan(selected, tasks, reasons, simulator, enabled):
    """Union contributions before dropping redundant work. Default to the old bundle."""
    result = legacy(selected, simulator) if not enabled else set()
    for item in reasons:
        lanes = set(item["candidate"])
        rule = item.get("target_rule", {})
        if rule.get("rollout") == "compare":
            lanes.update(item["lanes"])
        owner = rule.get("owner")
        roles = legacy(lanes, simulator)
        if enabled and rule.get("rollout") == "enabled":
            if rule.get("decision") == "verified private implementation":
                if owner == "ios-toolchain":
                    roles = {TOOLCHAINS[item["path"]]}
                elif owner == "apple-reference":
                    roles = {ADAPTER}
                elif owner == "rn-ios":
                    roles = IOS.copy()  # the local XCFramework needs BOTH slices
            elif "apple-runtime" in rule.get("tasks", []):
                roles = {DESKTOP, DEVICE}
        roles.update(minimum(rule.get("tasks", [])))
        item["apple_targets"] = sorted(roles)
        result.update(roles)
    result.update(minimum(tasks))
    if {"macos", "headless"} & set(selected):
        result.add(DESKTOP)
    return sorted(result)


def validate(roles, selected, simulator, tasks):
    if (not isinstance(roles, list) or roles != sorted(set(roles)) or not set(roles) <= ALL
            or type(simulator) is not bool or not minimum(tasks) <= set(roles)
            or (DESKTOP in roles) != bool({"macos", "headless"} & set(selected))
            or ("apple" in selected) != bool(set(roles) - {DESKTOP})
            or ("apple" in selected and (SIM in roles) != simulator)):
        raise ValueError("Apple targets do not match selected checks")
    return roles
