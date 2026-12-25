import hashlib
import os
import plistlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from tools.release import build_native_sdk as native


class NativeDevelopmentSigningTest(unittest.TestCase):
    def test_signs_installed_bundle_before_manifest_hashing(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            def install(_target, _directory, output, *_args, **_kwargs):
                framework = output / 'lib/axiom.framework/Versions/A'
                framework.mkdir(parents=True)
                (framework / 'axiom').write_bytes(b'unsigned')
            def sign(output):
                (output / 'lib/axiom.framework/Versions/A/axiom').write_bytes(b'signed')
            with mock.patch.dict(os.environ, {}, clear=True), \
                 mock.patch.object(native, '_compile_install', side_effect=install) as compile_install, \
                 mock.patch.object(native, 'sign_macos_development_framework', side_effect=sign) as signer, \
                 mock.patch.object(native.subprocess, 'check_output', side_effect=['a' * 40, '']):
                manifest = native.build('macos-arm64', root / 'build', root / 'install', offline=True,
                                        macos_adhoc_sign=True, skia_install_root=root / 'skia')
            compile_install.assert_called_once_with('macos-arm64', root / 'build', root / 'install', None, True,
                                                    True, skia_cache=None, skia_install_root=root / 'skia')
            signer.assert_called_once_with(root / 'install')
            self.assertTrue(manifest['macos_adhoc_signed'])
            self.assertEqual(manifest['files']['lib/axiom.framework/Versions/A/axiom'],
                             hashlib.sha256(b'signed').hexdigest())

    def test_signing_is_opt_in_and_rejects_other_targets(self):
        with tempfile.TemporaryDirectory() as tmp, \
             mock.patch.dict(os.environ, {}, clear=True), \
             mock.patch.object(native, '_compile_install') as compile_install:
            with self.assertRaises(ValueError):
                native.build('windows-x64', Path(tmp) / 'build', Path(tmp) / 'install', macos_adhoc_sign=True)
            compile_install.assert_not_called()

    def test_signing_failure_does_not_emit_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            def install(_target, _directory, output, *_args, **_kwargs):
                (output / 'lib/axiom.framework').mkdir(parents=True)
            with mock.patch.dict(os.environ, {}, clear=True), \
                 mock.patch.object(native, '_compile_install', side_effect=install), \
                 mock.patch.object(native, 'sign_macos_development_framework',
                                   side_effect=subprocess.CalledProcessError(1, 'codesign')):
                with self.assertRaises(subprocess.CalledProcessError):
                    native.build('macos-arm64', root / 'build', root / 'install', macos_adhoc_sign=True)
            self.assertFalse((root / 'install/native-manifest.json').exists())

    @unittest.skipUnless(sys.platform == 'darwin' and shutil.which('codesign') and shutil.which('clang')
                         and shutil.which('ditto') and shutil.which('unzip'), 'requires macOS signing tools')
    def test_real_framework_install_and_zip_retain_strict_signature(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            framework = root / 'install/lib/axiom.framework'
            version = framework / 'Versions/A'
            (version / 'Resources').mkdir(parents=True)
            (version / 'Headers').mkdir()
            (version / 'Headers/native.h').write_text('void axiom_test(void);\n')
            (version / 'Resources/Info.plist').write_bytes(plistlib.dumps({
                'CFBundleExecutable': 'axiom', 'CFBundleIdentifier': 'dev.mostorm.test.axiom',
                'CFBundlePackageType': 'FMWK', 'CFBundleVersion': '1'}))
            source = root / 'sample.c'
            source.write_text('void axiom_test(void) {}\n')
            subprocess.run(['clang', '-dynamiclib', str(source), '-o', str(version / 'axiom')], check=True)
            (framework / 'Versions/Current').symlink_to('A')
            for name in ('axiom', 'Headers', 'Resources'):
                (framework / name).symlink_to('Versions/Current/' + name)
            native.sign_macos_development_framework(root / 'install')
            self.assertTrue((version / '_CodeSignature/CodeResources').is_file())
            copy = root / 'copy/axiom.framework'
            shutil.copytree(framework, copy, symlinks=True)
            subprocess.run(['codesign', '--verify', '--strict', str(copy)], check=True)
            archive = root / 'framework.zip'
            subprocess.run(['ditto', '-c', '-k', '--sequesterRsrc', '--keepParent', str(copy), str(archive)], check=True)
            extracted = root / 'extracted'
            subprocess.run(['unzip', '-q', str(archive), '-d', str(extracted)], check=True)
            result = extracted / 'axiom.framework'
            for name in ('axiom', 'Headers', 'Resources', 'Versions/Current'):
                self.assertTrue((result / name).is_symlink(), name)
            subprocess.run(['codesign', '--verify', '--strict', str(result)], check=True)
            (result / 'Versions/A/Resources/Info.plist').write_text('tampered')
            self.assertNotEqual(subprocess.run(['codesign', '--verify', '--strict', str(result)],
                                               capture_output=True).returncode, 0)


if __name__ == '__main__':
    unittest.main()
