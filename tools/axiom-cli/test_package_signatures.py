#!/usr/bin/env python3
"""Regression tests with a disposable, locally ad hoc signed SDK copy.

This does not alter or qualify the supplied SDK, nor use a personal identity.
"""
import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
SDK = Path(sys.argv.pop(1)).resolve()
CLI = Path(sys.argv.pop(1)).resolve()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(*args):
    return subprocess.run(list(map(str, args)), capture_output=True, text=True)


def damage(path):
    data = bytearray(path.read_bytes())
    data[len(data) // 2] ^= 1
    path.write_bytes(data)


class Signatures(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="axiom-cli-signature-test-")
        cls.root = Path(cls.temp.name).resolve()
        cls.sdk = cls.root / "signed-fixture-sdk"
        shutil.copytree(SDK, cls.sdk, symlinks=True)
        framework = cls.sdk / "lib/axiom.framework"
        signed = run("/usr/bin/codesign", "--force", "--sign", "-", "--timestamp=none", framework)
        if signed.returncode:
            raise RuntimeError(signed.stderr)
        cls.refresh_sdk_manifest(cls.sdk)
        cls.good_zip = cls.root / "valid-fixture.zip"
        built = cls.package(cls.sdk, CLI, cls.good_zip)
        if built.returncode:
            raise RuntimeError(built.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    @staticmethod
    def refresh_sdk_manifest(sdk):
        path = sdk / "native-manifest.json"
        manifest = json.loads(path.read_text())
        for name in manifest["files"]:
            manifest["files"][name] = digest(sdk / name)
        seal = "lib/axiom.framework/Versions/A/_CodeSignature/CodeResources"
        manifest["files"][seal] = digest(sdk / seal)
        path.write_text(json.dumps(manifest, indent=2) + "\n")

    @staticmethod
    def package(sdk, cli, output):
        return run(sys.executable, SCRIPT_DIR / "package_macos.py", "--sdk", sdk, "--cli", cli,
                   "--cli-revision", "test-only", "--output", output)

    def test_good_archive_offline(self):
        result = run(sys.executable, SCRIPT_DIR / "verify_macos_package.py", self.good_zip)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("strict code signature verification passed", result.stdout)

    def test_packaging_rejects_framework_tamper(self):
        with tempfile.TemporaryDirectory(dir=self.root) as directory:
            root = Path(directory)
            sdk = root / "sdk"
            shutil.copytree(self.sdk, sdk, symlinks=True)
            resource = sdk / "lib/axiom.framework/Versions/A/Resources/Info.plist"
            resource.write_bytes(resource.read_bytes() + b"\n")
            self.refresh_sdk_manifest(sdk)  # isolate the signature check from hash mismatch
            archive = root / "should-not-exist.zip"
            result = self.package(sdk, CLI, archive)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("strict codesign failed for framework", result.stderr)
            self.assertFalse(archive.exists())
            self.assertFalse(archive.with_name(archive.name + ".sha256").exists())

    def test_packaging_rejects_cli_tamper(self):
        with tempfile.TemporaryDirectory(dir=self.root) as directory:
            root = Path(directory)
            cli = root / "axiom"
            shutil.copy2(CLI, cli)
            damage(cli)
            archive = root / "should-not-exist.zip"
            result = self.package(self.sdk, cli, archive)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("strict codesign failed for CLI", result.stderr)
            self.assertFalse(archive.exists())

    def test_packaging_rejects_missing_json_license_manifest_entry(self):
        with tempfile.TemporaryDirectory(dir=self.root) as directory:
            root = Path(directory)
            sdk = root / "sdk"
            shutil.copytree(self.sdk, sdk, symlinks=True)
            path = sdk / "native-manifest.json"
            manifest = json.loads(path.read_text())
            del manifest["files"]["licenses/nlohmann-json/LICENSE.MIT"]
            path.write_text(json.dumps(manifest))
            archive = root / "should-not-exist.zip"
            result = self.package(sdk, CLI, archive)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("SDK manifest missing CLI dependency license", result.stderr)
            self.assertFalse(archive.exists())

    def test_extraction_rejects_missing_json_license(self):
        with tempfile.TemporaryDirectory(dir=self.root) as directory:
            root = Path(directory)
            extracted = root / "unpacked"
            extracted.mkdir()
            result = run("/usr/bin/unzip", "-q", self.good_zip, "-d", extracted)
            self.assertEqual(result.returncode, 0, result.stderr)
            package = extracted / "axiom-cli-macos-arm64"
            (package / "licenses/nlohmann-json/LICENSE.MIT").unlink()
            archive = root / "missing-license.zip"
            result = subprocess.run(["/usr/bin/zip", "-q", "-r", "-y", "-X", str(archive), package.name],
                                    cwd=extracted, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = run(sys.executable, SCRIPT_DIR / "verify_macos_package.py", archive)
            self.assertNotEqual(result.returncode, 0)

    def assert_extraction_rejects_tamper(self, path, label):
        with tempfile.TemporaryDirectory(dir=self.root) as directory:
            root = Path(directory)
            extracted = root / "unpacked"
            extracted.mkdir()
            result = run("/usr/bin/unzip", "-q", self.good_zip, "-d", extracted)
            self.assertEqual(result.returncode, 0, result.stderr)
            package = extracted / "axiom-cli-macos-arm64"
            target = package / path
            damage(target)
            manifest_path = package / "CLI-MANIFEST.json"
            manifest = json.loads(manifest_path.read_text())
            manifest["files"][path] = digest(target)  # signature must fail even with a matching hash
            manifest_path.write_text(json.dumps(manifest, indent=2) + "\n")
            archive = root / "damaged.zip"
            result = subprocess.run(["/usr/bin/zip", "-q", "-r", "-y", "-X", str(archive), package.name],
                                    cwd=extracted, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = run(sys.executable, SCRIPT_DIR / "verify_macos_package.py", archive)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("strict codesign failed for " + label, result.stderr)

    def test_extraction_rejects_framework_tamper(self):
        self.assert_extraction_rejects_tamper("lib/axiom.framework/Versions/A/Resources/Info.plist", "framework")

    def test_extraction_rejects_cli_tamper(self):
        self.assert_extraction_rejects_tamper("bin/axiom", "CLI")


if __name__ == "__main__":
    unittest.main()
