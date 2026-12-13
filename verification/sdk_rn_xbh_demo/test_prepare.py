import hashlib
import json
import subprocess
import tempfile
import unittest
from pathlib import Path
import xml.etree.ElementTree as ET

from prepare import ANDROID, NATIVE_FILES, REPO, prepare, read_identity


class DemoProfileTest(unittest.TestCase):
    def test_s65_preview_keeps_the_android_rn_demo_entry_and_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            consumer = root / "consumer"
            app = consumer / "android/app"
            activity = app / "src/main/java/com/axiomsdkconsumer/MainApplication.kt"
            activity.parent.mkdir(parents=True)
            activity.write_text("PackageList(this).packages.apply {\n}")
            (app / "build.gradle").write_text('applicationId "com.axiomsdkconsumer"')
            (app / "src/main/AndroidManifest.xml").write_text(
                f'<manifest xmlns:android="{ANDROID}"><application android:label="@string/app_name"/></manifest>')
            entry = "export {default} from '@mostorm/axiom-react-native/demo';\n"
            (consumer / "App.tsx").write_text(entry)
            (consumer / "node_modules/react-native").mkdir(parents=True)
            native = root / "sdk"
            (native / "licenses").mkdir(parents=True)
            files = {}
            for name in NATIVE_FILES:
                path = native / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(name)
                files[name] = hashlib.sha256(path.read_bytes()).hexdigest()
            build = read_identity(REPO)
            (native / "native-manifest.json").write_text(json.dumps({
                "format": "axiom-native-development-v1",
                "target": "android-arm64-v8a",
                "source_revision": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=REPO, text=True).strip(),
                "sdk_version": build["displayVersion"],
                "files": files,
            }))
            attr = "{" + ANDROID + "}"

            for system_uid, package in (
                (False, "com.axiomsdkconsumer"),
                (True, "com.mostorm.axiom.xbhpreview"),
            ):
                with self.subTest(package=package):
                    target = root / package
                    prepare(consumer, target, "S65", system_uid, native)
                    staged = target / "android/app"
                    self.assertIn(f'applicationId "{package}"', (staged / "build.gradle").read_text())
                    self.assertEqual((target / "App.tsx").read_text(), entry)
                    self.assertEqual(
                        (staged / "src/main/java/com/axiomsdkconsumer/MainApplication.kt").read_text(),
                        "PackageList(this).packages.apply {\n}",
                    )
                    pkg = target / "node_modules/@mostorm/axiom-react-native"
                    self.assertEqual(json.loads((pkg / "package.json").read_text())["version"], build["version"])
                    self.assertIn("androidInkPreview", (pkg / "src/controller.ts").read_text())
                    adapter = target / "node_modules/@mostorm/axiom-react-native-android"
                    self.assertFalse((pkg / "android").exists())
                    self.assertTrue((adapter / "src/specs/AxiomCanvasViewNativeComponent.ts").is_file())
                    self.assertFalse((adapter / "src/specs/AxiomSelectionPopupNativeComponent.ts").exists())
                    for source, dest in NATIVE_FILES.items():
                        self.assertEqual((adapter / "native/android" / dest).read_bytes(), (native / source).read_bytes())
                    demo_source = pkg / "src"
                    for name in ("demo-icon-masks.ts", "demo-platform.tsx",
                                 "demo-windows-layout.mjs", "demo-windows-layout.d.mts"):
                        self.assertTrue((demo_source / name).is_file(), name)
                    manifest = ET.parse(staged / "src/main/AndroidManifest.xml").getroot()
                    self.assertEqual(manifest.get(attr + "sharedUserId"), "android.uid.system" if system_uid else None)
                    if not system_uid:
                        self.assertEqual(manifest.find("application").get(attr + "label"), "@string/app_name")
                    else:
                        self.assertEqual(manifest.find("application/meta-data").get(attr + "value"), "S65")
                    host = adapter / "android/host"
                    sdk = host / "src/main"
                    self.assertTrue((host / "build.gradle").is_file())
                    self.assertTrue((host / "CMakeLists.txt").is_file())
                    self.assertTrue((sdk / "cpp/axiom_jni.cpp").is_file())
                    for path in sdk.rglob("*"):
                        if path.suffix in (".kt", ".java", ".cpp"):
                            self.assertNotIn("com.facebook.react", path.read_text(), str(path))
                    self.assertTrue((sdk / "java/dev/mostorm/axiom/AxiomAndroidSession.kt").is_file())
                    self.assertFalse((adapter / "android/src/main/java/dev/mostorm/axiom/xbh").exists())
                    library = ET.parse(sdk / "AndroidManifest.xml").find("application/uses-native-library")
                    self.assertEqual(library.get(attr + "name"), "libAccelerateDraw.so")
                    self.assertEqual(library.get(attr + "required"), "false")
                    jni = sdk / "java/com/xbh/whiteboard/AccelerateDraw.java"
                    self.assertIn("refreshSurface(Surface", jni.read_text())
                    for method in ("accelerateInit", "startAccelerateDraw", "refreshAccelerateDraw",
                                   "stopAccelerateDraw", "accelerateDeInit"):
                        self.assertIn(method + "(", jni.read_text())
                    for name in ("XbhRegionPreview.java", "InkRegionDriver.java"):
                        self.assertTrue((sdk / "java/dev/mostorm/axiom/xbh" / name).is_file(), name)
                    self.assertIn("refreshStrategy", (pkg / "src/controller.ts").read_text())
                    self.assertIn("局部直刷", (pkg / "example.tsx").read_text())

            (native / "lib/libaxiom.so").write_bytes(b"stale")
            rejected = root / "stale"
            with self.assertRaisesRegex(ValueError, "matching Android arm64 SDK"):
                prepare(consumer, rejected, "S65", False, native)
            self.assertFalse(rejected.exists())
