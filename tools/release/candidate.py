"""Bind positive-Build producer evidence to this run, its configuration and final bytes."""
from tools.release import candidate_refs
import hashlib
import json
import os
from pathlib import Path
import re

from tools.release.version_identity import read_identity
from tools.release.windows_source import release
from tools.release.apple_source import manual as apple_manual, release as apple_release

ROOT = Path(__file__).resolve().parents[2]
NATIVE = ("ios-arm64", "ios-simulator-arm64", "macos-arm64", "android-arm64-v8a", "android-x86_64")
HOSTS = {"web": ("Linux", "X64", "build"), "windows": ("Windows", "X64", "build-windows"),
         "apple": ("macOS", "ARM64", "native")}
LOCKS = ("deps.lock.json", "semantic-sdk.lock.json", "r1-full-skia-sdk.lock.json")
SHA = r"[a-f0-9]{64}"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def contract(role, root=ROOT):
    """Recomputed inside each encrypted packet on both sides of the handoff."""
    if role not in HOSTS:
        return {}
    system, arch, job = HOSTS[role]
    targets = {"web": ["web-wasm32"], "windows": ["windows-x64-msvc-static"],
               "apple": list(NATIVE)}
    deps = json.loads((root / "deps.lock.json").read_text())["dependencies"]
    compilers = {"web": {"emscripten": deps["emscripten"]["version"]},
                 "windows": {"msvc": "14.51"},
                 "apple": {"apple": "AppleClang", "ndk": deps["android_ndk"]["version"]}}
    return dict(runner=system, arch=arch, producer=job, targets=targets[role], toolchain=compilers[role],
                generator="Ninja", config="Release", nearhub=True,
                locks={name: hashlib.sha256((root / name).read_text(encoding="utf-8").encode()).hexdigest()
                       for name in LOCKS})


def check_graph(folder, target, build):
    settings = {}
    for line in (folder / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        match = re.fullmatch(r"(\w+):\w+=(.*)", line)
        if match:
            settings[match[1]] = match[2]
    expected = dict(CMAKE_BUILD_TYPE="Release", CMAKE_GENERATOR="Ninja",
                    AXIOM_BUILD_NUMBER=str(build["buildNumber"]), AXIOM_ENABLE_NEARHUB_IMPORT="ON",
                    CANVAS_RENDER_ENABLE_SKIA_HEADLESS="ON", CANVAS_SEMANTIC_ENABLE_PROTOBUF="ON")
    if target == "web":
        expected.update(AXIOM_BUILD_JS_SDK="ON", AXIOM_CPU_PENDING_ERASE="ON")
        toolchain = Path(settings["CMAKE_TOOLCHAIN_FILE"])
        require(toolchain.as_posix().endswith("/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake"),
                "Unexpected Web compiler")
        version = json.loads((toolchain.parents[3] / "emscripten-version.txt").read_text())
        require(version == contract("web")["toolchain"]["emscripten"], "Wrong Emscripten revision")
    elif target == "windows":
        expected.update(CMAKE_MSVC_RUNTIME_LIBRARY="MultiThreaded", AXIOM_BUILD_WINDOWS_SDK="ON")
        compiler = settings["CMAKE_CXX_COMPILER"]
        if os.name == "nt" and "~" in compiler:
            compiler = str(Path(compiler).resolve(strict=True))
        compiler = compiler.replace("\\", "/").lower()
        require(re.search(r"/msvc/14\.51\.[0-9]+/bin/hostx64/x64/cl\.exe$", compiler),
                "Wrong MSVC compiler or architecture")
    else:
        expected["AXIOM_BUILD_NATIVE_SDK"] = "ON"
        if target.startswith("android-"):
            expected["ANDROID_ABI"] = target.removeprefix("android-")
            expected["ANDROID_STL"] = "c++_static"
            expected["ANDROID_PLATFORM"] = "android-26"
            toolchain = Path(settings["CMAKE_TOOLCHAIN_FILE"])
            require(toolchain.as_posix().endswith("/build/cmake/android.toolchain.cmake"), "Wrong NDK")
            revision = contract("apple")["toolchain"]["ndk"]
            require("Pkg.Revision = " + revision in (toolchain.parents[2] / "source.properties").read_text().splitlines(),
                    "Wrong NDK revision")
        else:
            require(Path(settings["CMAKE_CXX_COMPILER"]).name in ("clang++", "c++"), "Wrong Apple compiler")
            expected["CMAKE_OSX_ARCHITECTURES"] = "arm64"
            expected["CMAKE_OSX_DEPLOYMENT_TARGET"] = "15.0" if target == "macos-arm64" else "17.0"
            if target.startswith("ios-"):
                expected["CMAKE_OSX_SYSROOT"] = "iphonesimulator" if "simulator" in target else "iphoneos"
    require(all(settings.get(key) == value for key, value in expected.items()), f"Wrong SDK configuration for {target}")
    stamp = json.loads((folder / "axiom-sdk-version.json").read_text())
    require(all(stamp.get(k) == v for k, v in build.items()), "Wrong configured SDK Build")
    return digest(folder / "CMakeCache.txt")


def trusted(env):
    repo = "Mostorm-Labs/axiom"
    return (env.get("GITHUB_REPOSITORY") == repo and env.get("GITHUB_REPOSITORY_ID") == "1306396623"
            and env.get("GITHUB_WORKFLOW_REF") == repo + "/.github/workflows/sdk-preview-release.yml@" + env["GITHUB_REF"]
            and env.get("GITHUB_EVENT_NAME") == "push" and env.get("GITHUB_RUN_ATTEMPT") == "1"
            and env.get("GITHUB_REF_PROTECTED") == "true" and env.get("RUNNER_ENVIRONMENT") == "github-hosted")


def automatic_web(env):
    """Revalidate the assigned read-only Web producer before issuing a receipt."""
    if env.get('AXIOM_AUTO_PRODUCER') != 'true' or env.get('GITHUB_JOB') != 'build':
        return False
    from tools.release.exchange import automatic_producer
    return automatic_producer(env, 'web')


def automatic_handoff(env):
    """Authenticate the same-run hosted handoff before trusting job results."""
    if env.get('AXIOM_AUTO_HANDOFF') != 'true' or env.get('GITHUB_JOB') != 'handoff':
        return False
    from tools.release import trusted_run
    from tools.release.github_read import GitHubRead
    try:
        event = trusted_run.event_from_environment(env)
        proof = trusted_run.admit(event, 'handoff', api=GitHubRead(env['GH_TOKEN']).api)
        return (isinstance(proof, dict)
                and all(type(proof.get(key)) is int for key in ('run', 'attempt', 'build'))
                and proof == dict(run=int(env['GITHUB_RUN_ID']), attempt=int(env['GITHUB_RUN_ATTEMPT']), sha=env['GITHUB_SHA'],
                                  ref=env['GITHUB_REF'], build=int(env['GITHUB_RUN_NUMBER'])))
    except (KeyError, TypeError, ValueError, OSError):
        return False


def inspect(role, env=os.environ, root=ROOT):
    build = read_identity(root, env)
    manual_apple = (role == "apple" and env.get("GITHUB_EVENT_NAME") == "workflow_dispatch"
                    and env.get("GITHUB_REF") in ("refs/heads/main", "refs/tags/v" + build["version"])
                    and (apple_manual(env) or (
                        env.get("RUNNER_ENVIRONMENT") == "github-hosted"
                        and env.get("GITHUB_REPOSITORY") == "Mostorm-Labs/axiom"
                        and env.get("GITHUB_REPOSITORY_ID") == "1306396623"
                        and env.get("GITHUB_WORKFLOW_REF") == "Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@" + env.get("GITHUB_REF", "")
                        and env.get("GITHUB_RUN_ATTEMPT") == "1"
                        and env.get("GITHUB_REF_PROTECTED") == "true"
                        and env.get("AXIOM_MANUAL_REVIEW") == env.get("GITHUB_SHA")
                        and re.fullmatch("age1[a-z0-9]{58}", env.get("AXIOM_RECIPIENT", ""))
                        and not env.get("AXIOM_STORE_TOKEN"))))
    require(tuple(env[k] for k in ("RUNNER_OS", "RUNNER_ARCH", "GITHUB_JOB")) == HOSTS[role]
            and (manual_apple or ((release(env) if role == "windows" else (trusted(env) or (role == "web" and automatic_web(env)) or (role == "apple" and apple_release(env))))
                 and candidate_refs.full_ref(env["GITHUB_REF"], build["version"])))
            and env["GITHUB_RUN_NUMBER"] == str(build["buildNumber"]) and build["buildNumber"] > 0,
            "Wrong protected producer or Build")
    out = root / "out"
    if role != "apple":
        directory = out / ("preview-build-web" if role == "web" else "b")
        return {role: check_graph(directory, role, build)}
    result = {}
    for target in NATIVE:
        result[target] = check_graph(out / ("build-" + target), target, build)
        installed = out / ("install-" + target)
        manifest = installed / "native-manifest.json"
        data = json.loads(manifest.read_text())
        files = {p.relative_to(installed).as_posix(): digest(p) for p in installed.rglob("*")
                 if p.is_file() and p != manifest}
        require(data["target"] == target and data["source_revision"] == env["GITHUB_SHA"]
                and data["dirty"] is False and data["buildNumber"] == build["buildNumber"]
                and data["sdk_version"] == build["displayVersion"] and data["nearhub_legacy_import"] is True
                and files and data["files"] == files, "Changed native SDK before handoff")
    return result


def validate_receipts(needs, env):
    """A common-only proof never authorizes the first write on its own."""
    run, sha, tag = (env["GITHUB_" + k] for k in ("RUN_ID", "SHA", "REF"))
    build = read_identity(ROOT, env)
    automatic = automatic_handoff(env)
    require((trusted(env) or automatic) and candidate_refs.full_ref(tag, build["version"])
            and env["GITHUB_RUN_NUMBER"] == str(build["buildNumber"]) and build["buildNumber"] > 0
            and re.fullmatch("[1-9][0-9]*", run) and re.fullmatch("[a-f0-9]{40}", sha), "Wrong candidate")
    attempt = env['GITHUB_RUN_ATTEMPT']
    require(re.fullmatch('[1-9][0-9]*', attempt), 'Wrong attempt')
    proof = f"{run}:{attempt}:{sha}:{tag}"
    for name in ("identity", "mac-owner", "build", "build-windows", "native-sdk",
                 "regression-proof", "release-conformance", "protocol-candidate"):
        require(needs[name]["result"] == "success", f"Missing check for {name}")
    require(needs["regression-proof"]["outputs"]["evidence"] == "common:" + proof, "Wrong common proof")
    scope = needs["identity"]["outputs"]
    from tools.release.local_delivery import delivery_roles, include_mcp

    require(not scope.get("include_rn") and scope["include_mcp"] == str(include_mcp()).lower(),
            "Wrong signed scope")
    ids, packets = set(), set()
    for role, fixed in delivery_roles().items():
        job = {"web": "build", "apple": "native-sdk"}.get(role, "build-windows")
        outputs = needs[job]["outputs"]
        item = json.loads(outputs[role])
        require(item["role"] == role and item["revision"] == sha and item["run"] == run
                and item["sdk_version"] == build["displayVersion"] and item["version"] == build["version"]
                and item["buildNumber"] == build["buildNumber"] and item["contract"] == contract(role)
                and set(item["graphs"]) == (set(NATIVE) if role == "apple" else {role})
                and all(re.fullmatch(SHA, d) for d in item["graphs"].values())
                and set(item["digests"]) == fixed
                and all(re.fullmatch(SHA, d) for d in item["digests"].values()), "Wrong SDK receipt")
        if role == "windows":
            require(item["authenticode"] == "verified",
                    "Wrong signing policy")
        packet = outputs[role + "_packet"]
        require(re.fullmatch("[1-9][0-9]*:" + SHA, packet), "Wrong packet")
        identifier, digest = packet.split(":")
        require(identifier not in ids and digest not in packets, "Duplicate SDK packet")
        ids.add(identifier)
        packets.add(digest)
    windows = needs["build-windows"]["outputs"]
    require(not windows.get("winrn") and not windows.get("winrn_packet"), "Unexpected RNW producer")
    apple = needs["native-sdk"]["outputs"]
    require(apple["validation"] == proof and apple["semantic"] == "success", "Missing Apple or G1 checks")
    for key in ("ios_device", "ios_simulator", "adapter", "android_arm", "android_x64"):
        value = apple[key]
        require(re.fullmatch("[1-9][0-9]*", value) and value not in ids, "Missing or duplicate platform evidence")
        ids.add(value)
    if automatic:
        from tools.release import native_evidence
        from tools.release.github_read import GitHubRead
        native_evidence.verify(apple, run=run, attempt=attempt, sha=sha, api=GitHubRead(env['GH_TOKEN']).api)
    return proof


if __name__ == "__main__":
    result = validate_receipts(json.loads(os.environ["RESULTS"]), os.environ)
    print("Verified complete protected regression and producer receipts", result)
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        print("proof=" + result, file=output)
