import importlib.util
import json
from pathlib import Path
import struct
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / 'windows-remote/package_rnw.py'
spec = importlib.util.spec_from_file_location('package_rnw', SCRIPT)
package_rnw = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_rnw)


class WindowsRemotePackageTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.source = root / 'msbuild'
        self.native = root / 'native'
        self.output = root / 'package'
        self.revision = 'a' * 40
        for name in package_rnw.REQUIRED | {'localization/data.pri', 'symbols.pdb'}:
            target = self.source / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b'fixture')
        exe = b'MZ' + bytes(58) + struct.pack('<I', 64) + b'PE\0\0\x64\x86'
        for name in package_rnw.PE_PAYLOADS:
            (self.source / name).write_bytes(exe)
        (self.native / 'licenses').mkdir(parents=True)
        (self.native / 'licenses/license.txt').write_text('Test fixture', encoding='utf-8')
        package_rnw.write_json(self.native / 'native-manifest.json', {
            'target': 'windows-x64', 'source_revision': self.revision, 'dirty': False, 'sdk_version': '1.0.1.0',
            'files': {'bin/axiom.dll': package_rnw.sha256(self.source / 'axiom.dll'),
                      'assets/icudtl.dat': package_rnw.sha256(self.source / 'icudtl.dat')},
        })

    def make(self):
        return package_rnw.make_package(self.source, self.native, self.output, 'test-1', self.revision)

    def test_payload_survives_source_changes_and_carries_all_runtime_assets(self):
        report = self.make()
        (self.source / 'Bundle/index.windows.bundle').unlink()
        self.assertEqual(b'fixture', (self.output / 'Bundle/index.windows.bundle').read_bytes())
        manifest_path = self.output / package_rnw.MANIFEST
        self.assertEqual(report['manifestSha256'], package_rnw.sha256(manifest_path))
        manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
        names = {record['path'] for record in manifest['files']}
        self.assertEqual(names, package_rnw.REQUIRED | set(package_rnw.SCRIPTS) |
                         {'localization/data.pri', 'AxiomLicenses/license.txt', package_rnw.BUILD_INFO})
        with self.assertRaisesRegex(ValueError, 'Version already staged'):
            self.make()

    def test_incomplete_or_stale_sdk_is_never_staged(self):
        (self.source / 'icudtl.dat').write_text('stale', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'does not match the native install'):
            self.make()
        self.assertFalse(self.output.exists())
        (self.source / 'Bundle/index.windows.bundle').unlink()
        with self.assertRaisesRegex(ValueError, 'Incomplete bundled Release build'):
            self.make()
        self.assertFalse(self.output.exists())

    def test_missing_rnw_adapter_is_never_staged(self):
        (self.source / 'MostormAxiom.dll').unlink()
        with self.assertRaisesRegex(ValueError, 'Incomplete bundled Release build, missing: MostormAxiom.dll'):
            self.make()
        self.assertFalse(self.output.exists())

    def test_linked_input_is_never_staged(self):
        link = self.source / 'linked'
        try:
            link.symlink_to(self.native, target_is_directory=True)
        except OSError as error:
            self.skipTest(str(error))
        with self.assertRaisesRegex(ValueError, 'Linked output'):
            self.make()
        self.assertFalse(self.output.exists())
