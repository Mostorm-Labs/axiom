"""Compile both native families concurrently. Only the parent stages delivery."""
from concurrent.futures import ThreadPoolExecutor
from tools.release import candidate_refs
import json
import hashlib
import os
import re
from pathlib import Path
import subprocess
import stat
import sys
import tempfile

from tools.release import native_package as native
from tools.release.consumer_package import NATIVE_PLATFORM_TARGETS
from tools.release.version_identity import read_identity, manifest_identity

FAMILIES = {"apple": ("macos-arm64", "ios-arm64", "ios-simulator-arm64"),
            "android": ("android-arm64-v8a", "android-x86_64")}


def compile_family(family, targets):
    env = {key: os.environ[key] for key in (
        "PATH", "SSL_CERT_FILE", "AXIOM_SDK_MIRROR", "CANVAS_SKIA_SDK_BASE_URL",
        "ANDROID_NDK_HOME", "AXIOM_BUILD_NUMBER", "GITHUB_RUN_ATTEMPT", "GITHUB_ACTIONS",
        "GITHUB_RUN_NUMBER", "GITHUB_RUN_ID", "GITHUB_SHA", "GITHUB_EVENT_NAME", "GITHUB_REF",
        "GITHUB_REPOSITORY", "GITHUB_REPOSITORY_ID", "AXIOM_AUTO_APPLE", "DEVELOPER_DIR",
        "GIT_CONFIG_NOSYSTEM", "GIT_TERMINAL_PROMPT") if key in os.environ}
    with tempfile.TemporaryDirectory(prefix=family) as temp:
        env.update(HOME=temp, TMPDIR=temp, AXIOM_SDK_STORE=temp + "/store",
                   AXIOM_NATIVE_PARALLEL="3")
        for target in targets:
            subprocess.run([sys.executable, "tools/release/build_native_sdk.py",
                            "--target", target, "--build", "out/build-" + target,
                            "--output", "out/install-" + target, "--ndk", env["ANDROID_NDK_HOME"],
                            "--skia-cache", temp + "/skia"], env=env, check=True)


def stage(platform, repo, revision):
    build = read_identity(repo)
    targets = NATIVE_PLATFORM_TARGETS[platform]
    validated = {key: native.validate_install(repo / "out" / ("install-" + key), key,
                                             build["version"], revision) for key in sorted(targets)}
    feature = native.import_feature(validated)
    output = repo / "out" / ("payload-" + platform)
    native.copy_platform_payload(repo, platform, validated, output, adapter=False)
    manifest = {"format": "axiom-native-payload-v1", "platform": platform,
                "source_revision": revision, **manifest_identity(build), "targets": sorted(targets),
                "nearhub_legacy_import": feature, "files": native._package_files(output)}
    (output / "manifest.json").write_text(json.dumps(manifest, sort_keys=True))


def produce(repo, revision):
    def check():
        if native.source_identity(repo) != (revision, False):
            raise ValueError("untrusted native source")
        return subprocess.check_output(["git", "rev-parse", "HEAD^{tree}"], cwd=repo).strip()

    tree = check()
    with ThreadPoolExecutor(max_workers=2) as pool:
        tasks = [pool.submit(compile_family, name, targets) for name, targets in FAMILIES.items()]
        for task in tasks:
            task.result()
    if check() != tree:
        raise ValueError("native tree changed")
    for platform in ("android", "macos", "ios"):
        stage(platform, repo, revision)


def split_identity(repo, revision, env):
    """Bind an unsigned build to one protected tag attempt and checkout."""
    from tools.release.version_identity import regression_check, ci_build_number
    from tools.release.apple_source import release as apple_release
    automatic = env.get("AXIOM_AUTO_APPLE") == "true"
    if ((automatic and not apple_release(env))
            or (not automatic and (not regression_check(env) or env.get("GITHUB_REF_PROTECTED") != "true"))
            or (env.get("GITHUB_EVENT_NAME") != "push" and not (automatic and env.get("GITHUB_EVENT_NAME") == "workflow_dispatch"))
            or not re.fullmatch(r"[1-9][0-9]*", env.get("GITHUB_RUN_ATTEMPT", ""))
            or (not automatic and env.get("GITHUB_RUN_ATTEMPT") != "1")
            or env.get("AXIOM_REGRESSION_SHA") != revision
            or env.get("GITHUB_SHA") != revision or env.get("AXIOM_BUILD_NUMBER") != env.get("GITHUB_RUN_NUMBER")):
        raise ValueError("Untrusted native build identity")
    build = read_identity(repo, env)
    if (ci_build_number(env) != build["buildNumber"] or native.source_identity(repo) != (revision, False)
            or not re.fullmatch(r"[1-9][0-9]*", env.get("GITHUB_RUN_ID", ""))
            or not candidate_refs.full_ref(env["GITHUB_REF"], build["version"])):
        raise ValueError("Untrusted native checkout")
    tree = subprocess.check_output(["git", "--no-replace-objects", "rev-parse", "HEAD^{tree}"], cwd=repo).decode().strip()
    if not re.fullmatch(r"[0-9a-f]{40}", tree):
        raise ValueError("Invalid native source tree")
    return dict(run=env["GITHUB_RUN_ID"], attempt=int(env["GITHUB_RUN_ATTEMPT"]), revision=revision, ref=env["GITHUB_REF"],
                build=build["buildNumber"], version=build["version"], tree=tree)


def install_digests(repo, identity):
    result = {}
    for target in sorted(t for targets in FAMILIES.values() for t in targets):
        install = repo / "out" / ("install-" + target)
        native.validate_install(install, target, identity["version"], identity["revision"])
        manifest = install / "native-manifest.json"
        if install.is_symlink() or manifest.is_symlink() or not manifest.is_file():
            raise ValueError("Missing native install manifest")
        entries = {}
        root = install.resolve(strict=True)
        for current, directories, files in os.walk(root, followlinks=False):
            for name in sorted(directories + files):
                path = Path(current) / name
                relative = path.relative_to(root).as_posix()
                mode = path.lstat().st_mode
                if stat.S_ISLNK(mode):
                    if not path.resolve(strict=True).is_relative_to(root):
                        raise ValueError("External native install symlink")
                    entries[relative] = ["symlink", os.readlink(path)]
                elif stat.S_ISDIR(mode):
                    entries[relative] = ["directory"]
                elif stat.S_ISREG(mode):
                    with path.open("rb") as stream:
                        entries[relative] = ["file", hashlib.file_digest(stream, "sha256").hexdigest()]
                else:
                    raise ValueError("Unexpected native install entry")
        result[target] = hashlib.sha256(json.dumps(entries, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    return result


def compile_only(repo, revision, env=os.environ):
    """Compile all targets without signing, packaging or delivery credentials."""
    repo = Path(repo)
    source = split_identity(repo, revision, env)
    marker = repo / "out" / "native-unsigned-compilation.json"
    if marker.exists() or marker.is_symlink():
        raise ValueError("Stale native compilation marker")
    with ThreadPoolExecutor(max_workers=2) as pool:
        tasks = [pool.submit(compile_family, name, targets) for name, targets in FAMILIES.items()]
        for task in tasks:
            task.result()
    if split_identity(repo, revision, env) != source:
        raise ValueError("Native source changed during compilation")
    record = dict(source=source, installs=install_digests(repo, source))
    marker.parent.mkdir(parents=True, exist_ok=True)
    with marker.open("x", encoding="utf-8") as stream:
        json.dump(record, stream, sort_keys=True, separators=(",", ":"))
    return record


def stage_compiled(repo, revision, proof, env=os.environ):
    """Revalidate unsigned installs before staging; a workflow must verify proof."""
    repo = Path(repo)
    source = split_identity(repo, revision, env)
    if proof != ":".join(("common", source["run"], str(source["attempt"]), revision, source["ref"])):
        raise ValueError("Missing same-run regression proof")
    marker = repo / "out" / "native-unsigned-compilation.json"
    if marker.is_symlink() or not marker.is_file():
        raise ValueError("Missing native compilation marker")
    expected = dict(source=source, installs=install_digests(repo, source))
    if json.loads(marker.read_text(encoding="utf-8")) != expected:
        raise ValueError("Stale or changed native compilation")
    for platform in ("android", "macos", "ios"):
        stage(platform, repo, revision)


if __name__ == "__main__":
    if sys.argv[1:] == ["macos"]:
        stage("macos", Path.cwd(), os.environ["GITHUB_SHA"])
    elif sys.argv[1:] == ["compile"]:
        compile_only(Path.cwd(), os.environ["GITHUB_SHA"])
    elif sys.argv[1:] == ["stage"]:
        stage_compiled(Path.cwd(), os.environ["GITHUB_SHA"], os.environ["AXIOM_REGRESSION_PROOF"])
    elif len(sys.argv) == 1:
        produce(Path.cwd(), os.environ["GITHUB_SHA"])
    else:
        raise ValueError("unexpected native mode")
