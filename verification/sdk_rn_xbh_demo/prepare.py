#!/usr/bin/env python3
"""Stage the standard Android RN Demo with the Android SDK adapter."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(REPO))
from tools.release.version_identity import read_identity, render_sdk_files
from tools.release.android_host import stage_android_host

ANDROID = "http://schemas.android.com/apk/res/android"
DEMO_PACKAGE = "com.axiomsdkconsumer"
OEM_PACKAGE = "com.mostorm.axiom.xbhpreview"
NATIVE_FILES = {
    "include/axiom/native.h": "include/axiom/native.h",
    "lib/libaxiom.so": "lib/arm64-v8a/libaxiom.so",
}


def stage_local_package(package: Path, install: Path, build_number: int) -> None:
    rn = REPO / "sdk/react-native"
    shutil.copytree(rn / "android", package / "android", ignore=shutil.ignore_patterns(
        "build", ".gradle", ".cxx", ".kotlin"))
    stage_android_host(REPO, package / "android/host")
    shutil.copytree(rn / "src", package / "src")
    shutil.copytree(REPO / "sdk/api", package / "api")
    shutil.copy2(rn / "react-native.config.cjs", package)
    for path in (package / "src").rglob("*.ts"):
        path.write_text(path.read_text().replace("'../../api/", "'../api/"))
    (package / "example.tsx").write_text((rn / "example.tsx").read_text().replace("'../api/", "'./api/"))
    metadata = json.loads((rn / "package.json").read_text())
    metadata.update(private=True, buildNumber=build_number)
    (package / "package.json").write_text(json.dumps(metadata, indent=2) + "\n")
    render_sdk_files(REPO, package, build_number, api_only=True)
    native = package / "native/android"
    for source, destination in NATIVE_FILES.items():
        path = native / destination
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(install / source, path)


def prepare(consumer: Path, output: Path, product: str, system_uid: bool, install: Path) -> None:
    android_source = consumer / "android" / "app"
    main = Path("src/main")
    application = main / "java/com/axiomsdkconsumer/MainApplication.kt"
    gradle = (android_source / "build.gradle").read_text()
    entry = (android_source / application).read_text()
    if gradle.count(f'applicationId "{DEMO_PACKAGE}"') != 1 or entry.count("PackageList(this).packages.apply {") != 1:
        raise ValueError("expected the external AxiomSdkConsumer Android app")
    dependencies = consumer / "node_modules"
    if not (dependencies / "react-native").is_dir() or not re.fullmatch(r"[A-Za-z0-9_]+", product):
        raise ValueError("the external consumer's RN dependencies and a device product are required")
    if system_uid and product != "S65":
        raise ValueError("the OEM signing profile is for S65")
    if output.exists() or output.is_symlink():
        raise ValueError("choose a new staging directory")
    build = read_identity(REPO)
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=REPO, text=True).strip()
    native = json.loads((install / "native-manifest.json").read_text())
    if (native.get("format") != "axiom-native-development-v1" or
            native.get("target") != "android-arm64-v8a" or native.get("source_revision") != revision or
            native.get("sdk_version") != build["displayVersion"] or
            any(native["files"].get(name) != hashlib.sha256((install / name).read_bytes()).hexdigest()
                for name in NATIVE_FILES)):
        raise ValueError("use the matching Android arm64 SDK install from this worktree")

    shutil.copytree(consumer, output, ignore=shutil.ignore_patterns(
        "node_modules", "ios", "build", ".gradle", ".cxx", ".kotlin", ".git"))
    dest_dependencies = output / "node_modules"
    dest_scope = dest_dependencies / "@mostorm"
    dest_scope.mkdir(parents=True)
    for source in dependencies.iterdir():
        if source.name != "@mostorm":
            (dest_dependencies / source.name).symlink_to(source.resolve(), target_is_directory=source.is_dir())
    for source in (dependencies / "@mostorm").glob("*"):
        if source.name not in ("axiom-react-native", "axiom-react-native-android"):
            (dest_scope / source.name).symlink_to(source.resolve(), target_is_directory=source.is_dir())

    # Metro must watch the real paths behind the shared dependency symlinks.
    (output / "metro.config.js").write_text(
        "const {getDefaultConfig, mergeConfig} = require('@react-native/metro-config');\n"
        "const path = require('node:path');\n"
        f"const shared = {json.dumps(str(dependencies))};\n"
        "module.exports = mergeConfig(getDefaultConfig(__dirname), {\n"
        "  watchFolders: [shared],\n"
        "  resolver: {nodeModulesPaths: [path.join(__dirname, 'node_modules'), shared]},\n"
        "});\n")

    stage_local_package(dest_scope / "axiom-react-native", install, build["buildNumber"])
    app = output / "android" / "app"
    if system_uid:
        (app / "build.gradle").write_text(gradle.replace(
            f'applicationId "{DEMO_PACKAGE}"', f'applicationId "{OEM_PACKAGE}"'))

    ET.register_namespace("android", ANDROID)
    manifest_path = app / main / "AndroidManifest.xml"
    manifest = ET.parse(manifest_path)
    attr = "{" + ANDROID + "}"
    if system_uid:
        manifest.getroot().set(attr + "sharedUserId", "android.uid.system")
    else:
        manifest.getroot().attrib.pop(attr + "sharedUserId", None)
    application_node = manifest.getroot().find("application")
    if system_uid:
        application_node.set(attr + "label", "Axiom XBH Demo")
        ET.SubElement(application_node, "meta-data", {
            attr + "name": "dev.mostorm.axiom.xbh.product", attr + "value": product,
        })
    manifest.write(manifest_path, encoding="utf-8", xml_declaration=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--consumer", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--native-install", type=Path, required=True, help="local Android arm64 SDK install")
    parser.add_argument("--product", required=True, help="exact Build.PRODUCT of the test display")
    parser.add_argument("--system-uid", action="store_true", help="requires the matching OEM APK signature")
    args = parser.parse_args()
    prepare(args.consumer.resolve(), args.output.resolve(), args.product, args.system_uid,
            args.native_install.resolve())
