import tempfile
import unittest
from pathlib import Path
import xml.etree.ElementTree as ET

from prepare import ANDROID, prepare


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
            common = consumer / "node_modules/@mostorm/axiom-react-native"
            (common / "android").mkdir(parents=True)
            (common / "api").mkdir()
            (common / "example.tsx").touch()
            attr = "{" + ANDROID + "}"

            for system_uid, package in (
                (False, "com.axiomsdkconsumer"),
                (True, "com.mostorm.axiom.xbhpreview"),
            ):
                with self.subTest(package=package):
                    target = root / package
                    prepare(consumer, target, "S65", system_uid)
                    staged = target / "android/app"
                    self.assertIn(f'applicationId "{package}"', (staged / "build.gradle").read_text())
                    self.assertEqual((target / "App.tsx").read_text(), entry)
                    demo_source = target / "node_modules/@mostorm/axiom-react-native/src"
                    for name in ("demo-icon-masks.ts", "demo-platform.tsx",
                                 "demo-windows-layout.mjs", "demo-windows-layout.d.mts"):
                        self.assertTrue((demo_source / name).is_file(), name)
                    manifest = ET.parse(staged / "src/main/AndroidManifest.xml").getroot()
                    self.assertEqual(manifest.get(attr + "sharedUserId"), "android.uid.system" if system_uid else None)
                    if not system_uid:
                        self.assertEqual(manifest.find("application").get(attr + "label"), "@string/app_name")
                    library = manifest.find("application/uses-native-library")
                    self.assertEqual(library.get(attr + "name"), "libAccelerateDraw.so")
                    self.assertEqual(library.get(attr + "required"), "false")
                    jni = staged / "src/main/java/com/xbh/whiteboard/AccelerateDraw.java"
                    self.assertIn("refreshSurface(Surface", jni.read_text())
                    self.assertNotIn("startAccelerateDraw", jni.read_text())
