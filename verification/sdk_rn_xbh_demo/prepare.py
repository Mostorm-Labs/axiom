#!/usr/bin/env python3
"""Stage the standard Android RN Demo with its optional S65 host module."""

import argparse
import json
from pathlib import Path
import re
import shutil
import xml.etree.ElementTree as ET


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
ANDROID = "http://schemas.android.com/apk/res/android"
DEMO_PACKAGE = "com.axiomsdkconsumer"
OEM_PACKAGE = "com.mostorm.axiom.xbhpreview"


def prepare(consumer: Path, output: Path, product: str, system_uid: bool) -> None:
    android_source = consumer / "android" / "app"
    main = Path("src/main")
    application = main / "java/com/axiomsdkconsumer/MainApplication.kt"
    gradle = (android_source / "build.gradle").read_text()
    entry = (android_source / application).read_text()
    if gradle.count(f'applicationId "{DEMO_PACKAGE}"') != 1 or entry.count("PackageList(this).packages.apply {") != 1:
        raise ValueError("expected the external AxiomSdkConsumer Android app")
    dependencies = consumer / "node_modules"
    common = dependencies / "@mostorm" / "axiom-react-native"
    if not (common / "example.tsx").is_file() or not re.fullmatch(r"[A-Za-z0-9_]+", product):
        raise ValueError("the matching local RN package and a device product are required")
    if system_uid and product != "S65":
        raise ValueError("the OEM signing profile is for S65")
    if output.exists() or output.is_symlink():
        raise ValueError("choose a new staging directory")

    shutil.copytree(consumer, output, ignore=shutil.ignore_patterns(
        "node_modules", "ios", "build", ".gradle", ".cxx", ".kotlin", ".git"))
    dest_dependencies = output / "node_modules"
    dest_scope = dest_dependencies / "@mostorm"
    dest_scope.mkdir(parents=True)
    for source in dependencies.iterdir():
        if source.name != "@mostorm":
            (dest_dependencies / source.name).symlink_to(source.resolve(), target_is_directory=source.is_dir())
    for source in (dependencies / "@mostorm").iterdir():
        target = dest_scope / source.name
        if source.name == "axiom-react-native":
            shutil.copytree(source, target, ignore=shutil.ignore_patterns(
                "node_modules", "build", ".gradle", ".cxx", ".kotlin"))
        else:
            target.symlink_to(source.resolve(), target_is_directory=source.is_dir())

    # Metro must watch the real paths behind the shared dependency symlinks.
    (output / "metro.config.js").write_text(
        "const {getDefaultConfig, mergeConfig} = require('@react-native/metro-config');\n"
        "const path = require('node:path');\n"
        f"const shared = {json.dumps(str(dependencies))};\n"
        "module.exports = mergeConfig(getDefaultConfig(__dirname), {\n"
        "  watchFolders: [shared],\n"
        "  resolver: {nodeModulesPaths: [path.join(__dirname, 'node_modules'), shared]},\n"
        "});\n")

    dest_common = dest_scope / "axiom-react-native"
    demo = (REPO / "sdk/react-native/example.tsx").read_text()
    (dest_common / "example.tsx").write_text(demo.replace("'../api/", "'./api/"))
    (dest_common / "src").mkdir(exist_ok=True)
    for name in ("demo-icon-masks.ts", "demo-platform.tsx", "demo-windows-layout.mjs", "demo-windows-layout.d.mts"):
        shutil.copy2(REPO / "sdk/react-native/src" / name, dest_common / "src" / name)
    shutil.copy2(REPO / "sdk/react-native/android/build.gradle", dest_common / "android" / "build.gradle")
    for name in ("demo-controls.mjs", "demo-controls.d.mts", "demo-board-file.mjs", "demo-board-file.d.mts"):
        shutil.copy2(REPO / "sdk/api" / name, dest_common / "api" / name)
    app = output / "android" / "app"
    if system_uid:
        (app / "build.gradle").write_text(gradle.replace(
            f'applicationId "{DEMO_PACKAGE}"', f'applicationId "{OEM_PACKAGE}"'))
    (app / application).write_text(entry.replace("PackageList(this).packages.apply {",
        "PackageList(this).packages.apply {\n          add(dev.mostorm.axiom.xbh.XbhPreviewPackage())"))
    shutil.copytree(REPO / "sdk/react-native/demo/android/java", app / main / "java", dirs_exist_ok=True)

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
    ET.SubElement(application_node, "uses-native-library", {
        attr + "name": "libAccelerateDraw.so", attr + "required": "false"})
    ET.SubElement(application_node, "meta-data", {
        attr + "name": "dev.mostorm.axiom.xbh.product", attr + "value": product})
    manifest.write(manifest_path, encoding="utf-8", xml_declaration=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--consumer", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--product", required=True, help="exact Build.PRODUCT of the test display")
    parser.add_argument("--system-uid", action="store_true", help="requires the matching OEM APK signature")
    args = parser.parse_args()
    prepare(args.consumer.resolve(), args.output.resolve(), args.product, args.system_uid)
