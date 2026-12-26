import hashlib
import importlib.util
import json
import re
from pathlib import Path
import tempfile
import unittest
import zipfile

from tools.release.consumer_package import JS_REQUIRED
from tools.release.npm_publish import prepare_web_preview

REPO = Path(__file__).resolve().parents[3]
REVISION = 'd' * 40
REGISTRY = 'https://npm.nearhub.cc/'


class NpmPublicationTest(unittest.TestCase):
    def test_package_is_publishable_only_to_the_requested_scope_and_registry(self):
        package = json.loads((REPO / 'sdk/web/package.json').read_text())
        self.assertEqual(package['name'], '@mostorm/axiom')
        self.assertIs(package.get('private'), False)
        self.assertEqual(package['publishConfig'], {'access': 'restricted', 'registry': REGISTRY, 'tag': 'latest'})
        self.assertIn('manifest.json', package['files'])
        self.assertEqual(package['version'], json.loads((REPO / 'sdk/version.json').read_text())['version'])
        wrapper = (REPO / 'sdk/web/axiom.mjs').read_text()
        types = (REPO / 'sdk/web/axiom.d.mts').read_text()
        common = (REPO / 'sdk/api/axiom.mjs').read_text()
        declarations = (REPO / 'sdk/api/axiom.d.mts').read_text()
        versions = re.findall(r"SDK_VERSION\s*(?:=|:)\s*'([^']+)'", common + '\n' + declarations)
        versions += re.findall(r"readonly version:\s*'([^']+)'", types)
        self.assertEqual(versions, [package['version'] + '.' + str(package['buildNumber'])] * 3,
                         'wrapper, declarations and native engine must report one SDK version')

    def prepare(self, archive, output, revision=REVISION):
        spec = importlib.util.find_spec('tools.release.npm_publish')
        self.assertIsNotNone(spec, 'missing verified Release-to-npm preparation entry')
        from tools.release.npm_publish import prepare_package
        return prepare_package(archive, output, revision)

    def archive(self, root, *, metadata=None, revision=REVISION, kind='js-sdk',
                extra=None, corrupt=None, version=None):
        package = json.loads((REPO / 'sdk/web/package.json').read_text())
        package.update(metadata or {})
        payload = {name: b'verification fixture, not product evidence' for name in JS_REQUIRED}
        payload['licenses/semantic/Protobuf.txt'] = b'license fixture'
        payload['package.json'] = json.dumps(package).encode()
        payload.update(extra or {})
        manifest = {'format': 'axiom-sdk-preview-v1', 'kind': kind,
                    'source_revision': revision, 'version': package['version'], 'buildNumber': package['buildNumber'],
                    'sdk_version': package['version'] + '.' + str(package['buildNumber']) if version is None else version,
                    'files': {k: hashlib.sha256(v).hexdigest() for k, v in payload.items()}}
        if corrupt:
            payload[corrupt] += b'tampered'
        archive = root / 'sdk.zip'
        with zipfile.ZipFile(archive, 'w') as z:
            for name, data in payload.items():
                z.writestr(name, data)
            z.writestr('manifest.json', json.dumps(manifest))
        return archive

    def test_verified_release_bytes_are_extracted_without_rewriting(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); archive = self.archive(root); output = root / 'npm'
            result = self.prepare(archive, output)
            self.assertEqual(result['name'], '@mostorm/axiom')
            with zipfile.ZipFile(archive) as z:
                for name in z.namelist():
                    self.assertEqual((output / name).read_bytes(), z.read(name))

    def test_web_preview_preserves_the_verified_sdk_build_and_hashes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = self.archive(root, metadata={'buildNumber': 42})
            output = root / 'npm'
            version = prepare_web_preview(archive, output, REVISION, 42, '123', '1')
            package = json.loads((output / 'package.json').read_text())
            manifest = json.loads((output / 'manifest.json').read_text())
            self.assertEqual(version, f"{manifest['version']}-web.123.1")
            self.assertEqual(package['name'], '@mostorm/axiom')
            self.assertEqual(package['version'], version)
            self.assertEqual(package['buildNumber'], 42)
            self.assertEqual(package['publishConfig'],
                             {'registry': REGISTRY, 'access': 'restricted', 'tag': 'web-preview'})
            self.assertEqual(manifest['sdk_version'], f"{manifest['version']}.42")
            self.assertEqual(manifest['source_revision'], REVISION)
            self.assertEqual(manifest['npm_preview'], {
                'name': '@mostorm/axiom', 'version': version, 'tag': 'web-preview',
                'run_id': '123', 'run_attempt': '1',
                'source_archive_sha256': hashlib.sha256(archive.read_bytes()).hexdigest(),
            })
            with zipfile.ZipFile(archive) as original:
                for name, digest in manifest['files'].items():
                    data = (output / name).read_bytes()
                    self.assertEqual(hashlib.sha256(data).hexdigest(), digest)
                    if name != 'package.json':
                        self.assertEqual(data, original.read(name))

    def test_web_preview_rejects_a_rebuild_or_foreign_build_number(self):
        for build, run_id, attempt in ((43, '123', '1'), (42, '123', '2'), (42, '0', '1')):
            with self.subTest(build=build, run=run_id, attempt=attempt), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                archive = self.archive(root, metadata={'buildNumber': 42})
                with self.assertRaises(ValueError):
                    prepare_web_preview(archive, root / 'npm', REVISION, build, run_id, attempt)

    def test_rejects_corrupt_bytes_before_creating_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); archive = self.archive(root, corrupt='axiom.wasm')
            with self.assertRaisesRegex(ValueError, 'hash'):
                self.prepare(archive, root / 'npm')
            self.assertFalse((root / 'npm').exists())

    def test_rejects_wrong_source_kind_or_version(self):
        for options in ({'revision': 'e'*40}, {'kind': 'web-demo'}, {'version': '99.0.0-preview.1'}):
            with self.subTest(options=options), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp); archive = self.archive(root, **options)
                with self.assertRaisesRegex(ValueError, 'identity|version'):
                    self.prepare(archive, root / 'npm')

    def test_rejects_foreign_registry_scope_private_and_lifecycle_scripts(self):
        for metadata in ({'name': '@other/axiom'}, {'name': '@axiom/axiom'}, {'private': True},
                         {'publishConfig': {'registry': 'https://registry.npmjs.org/', 'tag': 'latest'}},
                         {'scripts': {'prepublishOnly': 'untrusted'}}):
            with self.subTest(metadata=metadata), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp); archive = self.archive(root, metadata=metadata)
                with self.assertRaises(ValueError):
                    self.prepare(archive, root / 'npm')

    def test_rejects_traversal_duplicates_symlinks_and_credentials(self):
        for name in ('../escape', '/escape', 'x\\escape', '.npmrc', 'nested/.npmrc', '.env', '.env.local'):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp); archive = self.archive(root, extra={name: b'forbidden'})
                with self.assertRaises(ValueError):
                    self.prepare(archive, root / 'npm')
                self.assertFalse((root / 'npm').exists())
        for duplicate in (False, True):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp); archive = self.archive(root)
                with zipfile.ZipFile(archive, 'a') as z:
                    info = zipfile.ZipInfo('link' if not duplicate else 'axiom.mjs')
                    info.create_system = 3; info.external_attr = 0o120777 << 16
                    z.writestr(info, b'axiom.mjs')
                with self.assertRaises(ValueError):
                    self.prepare(archive, root / 'npm')

    def test_same_build_worker_sidecars_are_required_for_root_consumer(self):
        expected={'internal/cpu-worker-kernel.mjs','internal/cpu-worker-kernel.wasm',
                  'internal/cpu-worker-build.mjs','internal/cpu-worker-client.mjs',
                  'internal/cpu-worker-thread.mjs','internal/cpu-worker-owner.mjs'}
        self.assertTrue(expected.issubset(JS_REQUIRED), 'Root SDK needs all matching Worker sidecars')

    def test_never_overwrites_existing_work(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); archive = self.archive(root); output = root / 'npm'
            output.mkdir(); (output / 'keep').write_text('user work')
            with self.assertRaises(ValueError):
                self.prepare(archive, output)
            self.assertEqual((output / 'keep').read_text(), 'user work')

    def test_rejects_prerelease_or_malformed_version_and_missing_npm_provenance(self):
        for metadata in ({'version': '1.0.0-preview.1'}, {'version': '01.0.0'}, {'files': ['*.mjs']}):
            with self.subTest(metadata=metadata), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp); archive = self.archive(root, metadata=metadata)
                with self.assertRaises(ValueError):
                    self.prepare(archive, root / 'npm')

    def test_build_metadata_cannot_relabel_a_verified_release(self):
        for number in (True, '0', -1, 1):
            with self.subTest(number=number), tempfile.TemporaryDirectory() as tmp:
                root=Path(tmp); archive=self.archive(root)
                with zipfile.ZipFile(archive) as z:
                    files={n:z.read(n) for n in z.namelist()}
                package=json.loads(files['package.json']); package['buildNumber']=number
                files['package.json']=json.dumps(package).encode()
                manifest=json.loads(files['manifest.json'])
                manifest['files']['package.json']=hashlib.sha256(files['package.json']).hexdigest()
                files['manifest.json']=json.dumps(manifest).encode()
                with zipfile.ZipFile(archive,'w') as z:
                    for name,data in files.items():z.writestr(name,data)
                with self.assertRaisesRegex(ValueError,'build|Build'):
                    self.prepare(archive,root/'npm')
                self.assertFalse((root/'npm').exists())

    def test_rejects_unmanifested_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); archive = self.archive(root)
            with zipfile.ZipFile(archive, 'a') as z:
                z.writestr('unexpected.txt', b'not bound to the release')
            with self.assertRaisesRegex(ValueError, 'file set'):
                self.prepare(archive, root / 'npm')

    def test_rejects_missing_required_assets_even_with_consistent_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); archive = self.archive(root)
            with zipfile.ZipFile(archive) as z:
                files = {name: z.read(name) for name in z.namelist() if name != 'axiom.wasm'}
            manifest = json.loads(files['manifest.json'])
            del manifest['files']['axiom.wasm']
            files['manifest.json'] = json.dumps(manifest).encode()
            with zipfile.ZipFile(archive, 'w') as z:
                for name, content in files.items():
                    z.writestr(name, content)
            with self.assertRaisesRegex(ValueError, 'missing required'):
                self.prepare(archive, root / 'npm')


if __name__ == '__main__':
    unittest.main()
