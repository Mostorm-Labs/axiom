"""One fresh, unqualified hosted-PR Apple graph per SDK. No remote cache."""
import contextlib
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

# xcrun name, Mach-O LC_BUILD_VERSION, deployment target, Clang target
SDK = {
    "macos-arm64": ("macosx", "MACOS", "15.0", "arm64-apple-macos15.0"),
    "ios-arm64": ("iphoneos", "IOS", "17.0", "arm64-apple-ios17.0"),
    "ios-simulator-arm64": ("iphonesimulator", "IOSSIMULATOR", "17.0", "arm64-apple-ios17.0-simulator"),
}
MODULES = sorted("render semantic scene editor interaction composition ink".split())


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def fingerprint(target):
    sdk, platform, minimum, triple = SDK[target]
    compiler = Path(output("xcrun", "--sdk", sdk, "--find", "clang++")).resolve(strict=True)
    with compiler.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    return dict(sdk=sdk, platform=platform, minimum=minimum, triple=triple, configuration="Release",
                compiler=str(compiler), compiler_sha256=digest, clang=output(compiler, "--version").splitlines()[0],
                xcode=output("xcodebuild", "-version"), sysroot=output("xcrun", "--sdk", sdk, "--show-sdk-path"),
                sdk_build=output("xcrun", "--sdk", sdk, "--show-sdk-build-version"))


def key(info):
    return hashlib.sha256(json.dumps(info, sort_keys=True).encode()).hexdigest()


def compile_probe(info, store, path, *options):
    # Exercise the compiler's own dependency scanner. A second invocation
    # without the output file must report a CAS hit and reproduce the bytes.
    obj = path / "probe.o"
    obj.unlink(missing_ok=True)
    cmd = [info["compiler"], "-target", info["triple"], "-isysroot", info["sysroot"],
           "-std=c++20", "-O3", "-DNDEBUG", "-fdepscan=inline", "-Xclang=-fcache-compile-job",
           "-Xclang=-fcas-path", "-Xclang=" + str(store), "-Rcompile-job-cache",
           *options, "-c", path / "probe.cpp", "-o", obj]
    result = subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=45)
    return result.stderr, hashlib.sha256(obj.read_bytes()).hexdigest()


def supported(info, store, path):
    (path / "value.hpp").write_text("#define VALUE 7\n")
    (path / "input.hpp").write_text('#include "value.hpp"\n')
    (path / "probe.cpp").write_text('#include "input.hpp"\nint value() { return VALUE; }\n')
    try:
        cold, original = compile_probe(info, store, path)
        warm, restored = compile_probe(info, store, path)
        if ("-Rcompile-job-cache-miss" not in cold or "-Rcompile-job-cache-hit" not in warm
                or restored != original):
            return False
        (path / "value.hpp").write_text("#define VALUE 9\n")
        header, updated = compile_probe(info, store, path)
        (path / "probe.cpp").write_text('#include "input.hpp"\nint value() { return VALUE+1; }\n')
        source, changed = compile_probe(info, store, path)
        flags, _ = compile_probe(info, store, path, "-O0")
    except (OSError, subprocess.SubprocessError):
        return False
    return (all("-Rcompile-job-cache-miss" in r for r in (header, source, flags))
            and len({original, updated, changed}) == 3)


@contextlib.contextmanager
def graph(target, directory):
    # Never restore actions/cache, accept a caller-supplied store, or move a
    # product between runners, attempts, targets, signing and release jobs.
    directory.mkdir(parents=True, exist_ok=False)
    info = fingerprint(target)
    namespace = key(info)
    with tempfile.TemporaryDirectory(dir=directory) as probe:
        enabled = supported(info, Path(probe) / "cas", Path(probe))
    store = tempfile.mkdtemp(prefix=namespace + "-", dir=directory) if enabled else ""
    print("Apple PR", target, info["sdk_build"], namespace,
          "Clang CAS probe miss -> hit" if enabled else "CAS unavailable, cold compilation", flush=True)
    options = dict(CMAKE_TOOLCHAIN_FILE=str(Path(__file__).with_name("apple_pr.cmake").resolve()),
                   AXIOM_PR_CAS=store, AXIOM_PR_SDK=info["sdk"])
    previous = {k: os.environ.get(k) for k in options}
    os.environ.update(options)
    try:
        yield info, store
    finally:
        for k, v in previous.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


def validate_binary(target, binary):
    _, platform, minimum, _ = SDK[target]
    fields = output("xcrun", "vtool", "-show-build", binary)
    if (output("xcrun", "lipo", "-archs", binary) != "arm64"
            or re.findall(r"(?m)^\s*platform\s+(\S+)", fields) != [platform]
            or re.findall(r"(?m)^\s*minos\s+(\S+)", fields) != [minimum]):
        raise ValueError("wrong native framework platform, architecture or deployment target")


def evidence(target, build, install, info, store):
    validate_binary(target, install / "lib/axiom.framework/axiom")
    cache = dict(re.findall(r"(?m)^(\w+):\w+=(.*)$", (build / "CMakeCache.txt").read_text()))
    if (cache["CMAKE_BUILD_TYPE"] != "Release" or cache["CMAKE_OSX_ARCHITECTURES"] != "arm64"
            or cache["AXIOM_PR_CAS"] != store or cache["AXIOM_PR_SDK"] != info["sdk"]
            or not Path(cache["CMAKE_CXX_COMPILER"]).samefile(info["compiler"])):
        raise ValueError("Apple build configuration changed")
    headers = sorted(p.parent.name.removeprefix("canvas_runtime_").removesuffix(".dir")
                     for p in (build / "runtime").rglob("cmake_pch.hxx.pch") if p.stat().st_size)
    commands = output("ninja", "-C", build, "-t", "commands", "axiom_native").splitlines()
    uses = [line for line in commands if "-include-pch" in line and " -c " in line]
    if (headers != MODULES or not all(any(f"canvas_runtime_{m}.dir/cmake_pch" in line for line in uses)
                                    for m in MODULES)):
        raise ValueError("missing or unexpected Apple precompiled header")
    if store and not all("-fdepscan=inline" in line and store in line for line in uses):
        raise ValueError("Apple job cache is not attached to the selected graph")
    return dict(platform=info["platform"], arch="arm64", toolchain=key(info), sdk_build=info["sdk_build"],
                configuration="Release", pch=headers, pch_users=len(uses), cache="job-local" if store else "cold")
