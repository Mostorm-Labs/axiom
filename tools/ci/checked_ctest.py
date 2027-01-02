"""Check the discovered set against the completed JUnit set, including required suites."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET

BOUNDARY = "axiom_verification_build_boundary"
PLATFORM = {"axiom_verification_" + name for name in (
    "platform_windows_test", "platform_windows_trace", "platform_android_test",
    "platform_apple_test", "platform_hooks_test", "platform_host_common_test",
    "build_boundary", "native_trace")}
SEMANTIC = {"CpuSnapshotEnvelope", "CpuErasePreparation", "CpuEraseAtomicAllocation",
            "SemanticCodec.ProtobufWirePresenceDistinguishesMissingExplicitZeroAndOne"}


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def fingerprint(directory):
    # The boundary test configures its own two fresh Ninja graphs, independent
    # of either parent's build directory. Only share across identical images.
    cache = {}
    for line in (directory / "CMakeCache.txt").read_text().splitlines():
        if line.startswith(("CMAKE_", "CANVAS_BUILD_", "BUILD_TESTING:", "AXIOM_BUILD_")) and "=" in line:
            name, value = line.split("=", 1)
            cache[name.split(":")[0]] = value
    inputs = [os.environ.get(key) for key in (
        "GITHUB_RUN_ID", "GITHUB_RUN_ATTEMPT", "GITHUB_SHA", "ImageOS", "ImageVersion", "RUNNER_ARCH")]
    if not all(inputs):
        return None
    if output("git", "rev-parse", "HEAD") != inputs[2]:
        raise ValueError("Invalid boundary checkout")
    if output("git", "status", "--porcelain", "--untracked-files=no"):
        return None
    inputs += [output("git", "rev-parse", "HEAD^{tree}"), output("cmake", "--version"),
               output("ninja", "--version"), sys.version]
    for key in ("CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER", "CMAKE_MAKE_PROGRAM"):
        if not cache.get(key) or not Path(cache[key]).is_file():
            return None
        tool = Path(cache[key])
        inputs.extend([str(tool), hashlib.sha256(tool.read_bytes()).hexdigest()])
    inputs.extend(sorted((k, v) for k, v in cache.items() if k.startswith(
        ("CANVAS_BUILD_", "AXIOM_BUILD_", "BUILD_TESTING", "CMAKE_C_FLAGS", "CMAKE_CXX_FLAGS", "CMAKE_GENERATOR", "CMAKE_BUILD_TYPE"))))
    inputs.extend(os.getenv(k, "") for k in ("WindowsSDKVersion", "VCToolsVersion", "CL", "_CL_", "CC", "CXX"))
    return "boundary-v1-" + hashlib.sha256(json.dumps(inputs).encode()).hexdigest()


def verify(expected, report):
    cases = ET.parse(report).findall(".//testcase")
    if (not cases or sorted(c.get("name") for c in cases) != sorted(expected)
            or any(c.get("status") not in ("run", "passed") or c.find("skipped") is not None
                   or c.find("failure") is not None or c.find("error") is not None for c in cases)):
        raise ValueError("Missing, skipped or failed CTest case")


def discover(command, required, minimum, *, drivers=None, arguments=None):
    tests = json.loads(output(*command, "--show-only=json-v1"))["tests"]
    names = {t["name"] for t in tests}
    if not required <= names or len(names) != len(tests) or len(names) < minimum:
        raise ValueError(f"Expected at least {minimum} unique tests, found {len(names)}, missing {required - names}")
    if drivers is not None:
        for test in tests:
            name = test["name"]
            argv = test.get("command")
            if not argv or name not in drivers or Path(argv[0]).name != drivers[name] + (".exe" if os.name == "nt" else ""):
                raise ValueError(f"Unbuilt or unexpected CTest driver for {name}")
            props = {p["name"]: p["value"] for p in test.get("properties", [])}
            if props.get("DISABLED") or props.get("WILL_FAIL"):
                raise ValueError(f"Disabled or inverted CTest case: {name}")
            if arguments is not None and name in arguments:
                if argv[1:] != arguments[name]:
                    raise ValueError(f"Unexpected CTest arguments for {name}: {argv[1:]}")
                # The exit status and the complete JUnit receipt must agree.
                # PASS_REGULAR_EXPRESSION can turn a non-zero exit into success.
                if {"PASS_REGULAR_EXPRESSION", "SKIP_REGULAR_EXPRESSION", "SKIP_RETURN_CODE"} & props.keys():
                    raise ValueError(f"Overridden CTest result for {name}")
                if name == "G5CrossframeHistoryRuntime" and props.get("ENVIRONMENT") != ["CFH_VERIFY=1"]:
                    raise ValueError("Missing cross-frame verification mode")
    return names


def run(directory, role):
    command = ["ctest", "--test-dir", str(directory)]
    report = directory / "checked.xml"
    exclude = None
    if role == "semantic":
        names = discover(command, SEMANTIC, 856)
    elif role == "bootstrap":
        command = ["ctest", "--preset", "host-debug"]
        report = directory / "semantic-ctest.xml"
        names = discover(command, {"OperationsTest.SequenceGapRejectsWholeBatch",
                                   "canvas_poc01_determinism_10"}, 24)
    elif role == "cli":
        command.extend(["-C", "Release"])
        names = discover(command, {"core", "mcp_backend_selector", "command_contract_types",
                                   "command_contract_generated", "cli"}, 5)
    elif role in ("producer", "consumer", "platform"):
        names = discover(command, PLATFORM, len(PLATFORM))
    else:
        raise ValueError("Unknown CTest role")
    if role in ("producer", "consumer"):
        proof = fingerprint(directory)
        if role == "consumer" and proof and os.environ.get("BOUNDARY_PROOF") == proof:
            print("Verified same-run Windows boundary", proof, flush=True)
            exclude = "^" + BOUNDARY + "$"
            names.remove(BOUNDARY)
        elif role == "consumer":
            print("No matching Windows proof, running both boundary graphs", flush=True)
    report.unlink(missing_ok=True)
    subprocess.run([*command, "--no-tests=error", "--output-on-failure", "--output-junit", str(report.resolve()),
                    *(["-E", exclude] if exclude else [])], check=True)
    verify(names, report)
    if role == "producer" and proof:
        print("Verified Windows boundary", proof)
        with open(os.environ["GITHUB_OUTPUT"], "a") as stream:
            print("boundary=" + proof, file=stream)


if __name__ == "__main__":
    run(Path(sys.argv[1]), sys.argv[2])
