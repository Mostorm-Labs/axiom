import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
import zipfile

from tools.release.build_preview import check_windows_consumers, check_windows_tests
from tools.release.preview_package import copy_published_imported_fonts, package_tree


class PreviewPackageTest(unittest.TestCase):
    def test_windows_requires_every_test_including_the_adapter(self):
        names = ['SDKWindowsPublicAdapter', *[f'case{i}' for i in range(33)]]
        for fault in (None, 'missing', 'duplicate', 'failure', 'skipped', 'error', 'notrun'):
            with self.subTest(fault=fault):
                suite = ET.Element('testsuite')
                for name in names:
                    ET.SubElement(suite, 'testcase', name=name, status='run')
                if fault is None:
                    check_windows_tests(suite, set(names))
                    continue
                if fault == 'missing':
                    suite.remove(suite[0])
                elif fault == 'duplicate':
                    suite[0].set('name', names[1])
                elif fault == 'notrun':
                    suite[0].set('status', fault)
                else:
                    ET.SubElement(suite[0], fault)
                with self.assertRaises(RuntimeError):
                    check_windows_tests(suite, set(names))

    def test_windows_consumers_bind_tested_bytes_and_identity(self):
        revision, version = 'c' * 40, '1.2.3.4'
        dll = hashlib.sha256(b'tested').hexdigest()
        info = dict(sdkVersion=version, sourceRevision=revision, dirty=False)
        receipt = dict(status='PASS', dll_sha256=dll, build_identity=info)
        for fault in (None, 'status', 'dll_sha256', 'dirty', 'sdkVersion', 'sourceRevision',
                      'install', 'sdk', 'demo', 'changed-zip', 'missing'):
            with self.subTest(fault=fault), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                assets = [root / 'sdk.zip', root / 'demo.zip']
                for asset, member in zip(assets, ('bin/axiom.dll', 'axiom.dll')):
                    with zipfile.ZipFile(asset, 'w') as archive:
                        archive.writestr(member, b'other' if fault == asset.stem else b'tested')
                digests = {a.name: hashlib.sha256(a.read_bytes()).hexdigest() for a in assets}
                if fault == 'changed-zip':
                    with zipfile.ZipFile(assets[0], 'a') as archive:
                        archive.writestr('extra', b'new')
                installed = dict(receipt, status='FAIL') if fault == 'install' else receipt
                (root / 'windows-external.json').write_text(json.dumps(installed))
                packed = dict(receipt)
                if fault in info:
                    packed['build_identity'] = {**info, fault: 'different'}
                if fault in ('status', 'dll_sha256'):
                    packed[fault] = 'different'
                if fault != 'missing':
                    (root / 'windows-zip-external.json').write_text(json.dumps(packed))
                proof = root / 'windows-consumers.json'
                if fault is None:
                    check_windows_consumers(root, assets, digests, dll, revision, version)
                    self.assertEqual(json.loads(proof.read_text())['digests'], digests)
                else:
                    with self.assertRaises((RuntimeError, FileNotFoundError)):
                        check_windows_consumers(root, assets, digests, dll, revision, version)
                    self.assertFalse(proof.exists())

    def test_preview_font_copy_is_allowlisted(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / 'imported'
            files = {
                'catalog.json', 'Excalifont/Excalifont-Regular.ttf', 'Excalifont/OFL.txt', 'Excalifont/README.md',
                'Xiaolai/Xiaolai-Regular.ttf', 'Xiaolai/OFL.txt', 'Xiaolai/README.md',
            }
            for name in files | {'Unpublished/font.ttf'}:
                path = source / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(name.encode())
            destination = root / 'fonts'
            copy_published_imported_fonts(source, destination)
            self.assertEqual(
                {p.relative_to(destination).as_posix(): p.read_bytes() for p in destination.rglob('*') if p.is_file()},
                {name: name.encode() for name in files},
            )

    def test_manifest_and_archive_preserve_exact_assets(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            stage = root / 'stage'
            (stage / 'sdk').mkdir(parents=True)
            (stage / 'sdk' / 'runtime.lib').write_bytes(b'library')
            (stage / 'README.md').write_text('consumer notes\n', encoding='utf-8')
            archive = root / 'asset.zip'
            package_tree(stage, archive, ['README.md', 'sdk/runtime.lib'], 'a' * 40, 'windows-sdk')
            with zipfile.ZipFile(archive) as z:
                self.assertEqual(z.read('sdk/runtime.lib'), b'library')
                manifest = json.loads(z.read('manifest.json'))
                self.assertEqual(manifest['source_revision'], 'a' * 40)
                self.assertEqual(manifest['files']['sdk/runtime.lib'], hashlib.sha256(b'library').hexdigest())

    def test_missing_required_file_does_not_create_archive(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            stage = root / 'stage'
            stage.mkdir()
            with self.assertRaises(ValueError):
                package_tree(stage, root / 'bad.zip', ['required.exe'], 'b' * 40, 'windows-demo')
            self.assertFalse((root / 'bad.zip').exists())

    def test_rejects_symlink_and_invalid_revision(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            stage = root / 'stage'
            stage.mkdir()
            (stage / 'ok').write_bytes(b'ok')
            with self.assertRaises(ValueError):
                package_tree(stage, root / 'bad.zip', ['ok'], 'not-a-revision', 'web-demo')
            (stage / 'link').write_bytes(b'link')
            with patch.object(Path, 'is_symlink', lambda path: path.name == 'link'):
                with self.assertRaises(ValueError):
                    package_tree(stage, root / 'bad.zip', ['ok'], 'c' * 40, 'web-demo')


if __name__ == '__main__':
    unittest.main()
