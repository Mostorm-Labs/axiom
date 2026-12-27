"""Compile both native families concurrently. Only the parent stages delivery."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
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
        "GITHUB_RUN_NUMBER", "GITHUB_RUN_ID", "GITHUB_SHA", "DEVELOPER_DIR",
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


if __name__ == "__main__":
    if sys.argv[1:] == ["macos"]:
        stage("macos", Path.cwd(), os.environ["GITHUB_SHA"])
    elif len(sys.argv) == 1:
        produce(Path.cwd(), os.environ["GITHUB_SHA"])
    else:
        raise ValueError("unexpected native mode")
