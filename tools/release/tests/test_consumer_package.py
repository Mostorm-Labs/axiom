import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile
from tools.release.consumer_package import (
    JS_REQUIRED, NATIVE_REQUIRED, package, require_sdk_only, validate_native_payload,
    validate_native_sdk_files, verify_demo_pairs, verify_release,
)
from tools.release.demo_package import WEB_DEMO_REQUIRED, WINDOWS_EXAMPLE
from tools.release.preview_package import EXTERNAL_FONT_PAYLOAD, package_tree
from tools.release.web_package import JS_BASE_REQUIRED, JS_IMPORT_REQUIRED, JS_COMMANDS_REQUIRED, validate_js_features

REPO = Path(__file__).resolve().parents[3]
REVISION = 'd' * 40


class WebImportPackageFeatures(unittest.TestCase):
    def test_worker_assets_match_feature_metadata(self):
        disabled = {'axiomFeatures': {'nearhubLegacyImport': False}}
        enabled = {'axiomFeatures': {'nearhubLegacyImport': True, 'webCommands': True}}
        previous = {'axiomFeatures': {'nearhubLegacyImport': True}}
        self.assertEqual(validate_js_features(previous, (*JS_BASE_REQUIRED, *JS_IMPORT_REQUIRED)), (*JS_BASE_REQUIRED, *JS_IMPORT_REQUIRED))
        with self.assertRaises(ValueError):
            validate_js_features(enabled, (*JS_BASE_REQUIRED, *JS_IMPORT_REQUIRED))
        self.assertEqual(validate_js_features(disabled, JS_BASE_REQUIRED), JS_BASE_REQUIRED)
        self.assertEqual(validate_js_features(enabled, JS_REQUIRED), JS_REQUIRED)
        with self.assertRaises(ValueError):
            validate_js_features(enabled, JS_BASE_REQUIRED)
        with self.assertRaises(ValueError):
            validate_js_features(disabled, (*JS_BASE_REQUIRED, JS_IMPORT_REQUIRED[0]))
WEB_WINDOWS = {
    'axiom-sdk-windows.zip': 'windows-sdk', 'axiom-sdk-js.zip': 'js-sdk',
    'axiom-demo-windows.zip': 'windows-demo', 'axiom-demo-web.zip': 'web-demo',
    'axiom-font-assets.zip': 'font-resources',
}
NATIVE_LIBRARIES = {
    'ios': 'axiom.xcframework/ios-arm64/axiom.framework/axiom',
    'macos': 'axiom.framework/axiom',
    'android-arm64-v8a': 'lib/arm64-v8a/libaxiom.so',
    'android-x86_64': 'lib/x86_64/libaxiom.so',
}
NATIVE_RESOURCES = {
    'licenses/skia/Skia.txt', 'licenses/semantic/Protobuf.txt',
    'licenses/semantic/Abseil.txt', 'licenses/nlohmann-json/LICENSE.MIT',
}


def write_file(root, name, data):
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def web_windows_archives(root, release, version, build, *, web_demo_identity=None):
    for name, kind in WEB_WINDOWS.items():
        stage = root / kind
        if kind == 'font-resources':
            for file in EXTERNAL_FONT_PAYLOAD:
                write_file(stage, file, b'fixture')
            package_tree(stage, release / name, EXTERNAL_FONT_PAYLOAD, REVISION, kind,
                         version=version, build_number=build)
            continue
        write_file(stage, 'payload', b'fixture')
        package_version, package_build = web_demo_identity if kind == 'web-demo' and web_demo_identity else (version, build)
        if kind == 'windows-sdk':
            write_file(stage, 'lib/axiom.lib', b'fixture')
            write_file(stage, 'bin/axiom.dll', b'fixture')
            write_file(stage, 'bin/share/axiom/icudtl.dat', b'fixture')
        if kind == 'windows-demo':
            for file in ('axiom_example.exe', 'axiom.dll', 'icudtl.dat',
                         *('example/' + name for name in WINDOWS_EXAMPLE),
                         *('share/axiom/' + name for name in EXTERNAL_FONT_PAYLOAD)):
                write_file(stage, file, b'fixture')
        if kind == 'web-demo':
            for file in WEB_DEMO_REQUIRED:
                write_file(stage, file, b'fixture')
        if kind in ('js-sdk', 'web-demo'):
            for file in JS_REQUIRED:
                write_file(stage, file, b'fixture')
            write_file(stage, 'package.json', json.dumps({'version': package_version, 'buildNumber': package_build}).encode())
        package_tree(stage, release / name, ['payload'], REVISION, kind, version=package_version, build_number=package_build)


def rn_package_fixtures(root, version, build):
    ios_root = 'native/apple/axiom.xcframework'
    macos_root = 'native/macos/axiom.framework'
    ios_files = {f'{ios_root}/Info.plist': b'xcframework metadata'}
    for variant in ('ios-arm64', 'ios-arm64-simulator'):
        framework = f'{ios_root}/{variant}/axiom.framework'
        ios_files.update({f'{framework}/Headers/native.h': b'public header',
                          f'{framework}/Info.plist': b'framework metadata',
                          f'{framework}/axiom': variant.encode()})
    for platform, targets, payload in (
        ('ios', ['ios-arm64', 'ios-simulator-arm64'], ios_files),
        ('macos', ['macos-arm64'], {f'{macos_root}/axiom': b'macos',
                                  f'{macos_root}/Headers/native.h': b'public header',
                                  f'{macos_root}/Resources/Info.plist': b'framework metadata'}),
        ('android', ['android-arm64-v8a', 'android-x86_64'], {
            'native/android/lib/arm64-v8a/libaxiom.so': b'arm64-v8a',
            'native/android/lib/x86_64/libaxiom.so': b'x86_64',
        }),
    ):
        package = root / f'payload-{platform}'
        if platform == 'android':
            from tools.release.android_host import ANDROID_HOST_FILES
            payload.update({f'android/host/{name}': (REPO / 'sdk/android' / name).read_bytes()
                            for name in ANDROID_HOST_FILES})
        payload.update({f'native/{name}': name.encode() for name in NATIVE_RESOURCES})
        include_root = 'native/android/include' if platform == 'android' else 'native/include'
        payload[f'{include_root}/axiom/native.h'] = b'public header'
        payload.update({'src/specs/NativeAxiom.ts': b'adapter', 'package.json': b'{}'})
        for name, data in payload.items():
            write_file(package, name, data)
        manifest = {'format': 'axiom-native-payload-v1', 'platform': platform,
                    'version': version, 'buildNumber': build, 'sdk_version': f'{version}.{build}',
                    'source_revision': REVISION, 'targets': targets, 'nearhub_legacy_import': True,
                    'files': {name: hashlib.sha256(data).hexdigest() for name, data in payload.items()}}
        write_file(package, 'manifest.json', json.dumps(manifest).encode())


class ConsumerPayloadTest(unittest.TestCase):
    def test_sdk_rejects_demo_or_verification_files(self):
        for name in ('api/demo-controls.mjs', 'demo-boards.mjs', 'example.html', 'serve.py',
                     'example/main.cpp', 'verification/bridge.cpp'):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Demo files'):
                require_sdk_only([name])

    def test_windows_example_ships_in_demo_without_verification_sources(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in NATIVE_REQUIRED:
                write_file(root / 'sdk', name, b'fixture')
            for name in ('axiom_example.exe', 'axiom.dll', 'icudtl.dat',
                         *('share/axiom/' + n for n in EXTERNAL_FONT_PAYLOAD)):
                write_file(root / 'demo', name, b'fixture')
            sdk, demo = package('windows', root / 'sdk', root / 'demo', REPO, root / 'out', REVISION)
            with zipfile.ZipFile(sdk) as archive:
                require_sdk_only(archive.namelist())
                self.assertTrue(set(NATIVE_REQUIRED) <= set(archive.namelist()))
            with zipfile.ZipFile(demo) as archive:
                self.assertEqual({n.removeprefix('example/') for n in archive.namelist()
                                  if n.startswith('example/')}, set(WINDOWS_EXAMPLE))
                self.assertNotIn('example/bridge.cpp', archive.namelist())
                self.assertNotIn('example/load_library.c', archive.namelist())

    def test_release_rejects_different_demo_runtime_or_missing_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            web_windows_archives(root, root / 'release', '2.2.0', 1)
            payloads = {}
            for name, kind in WEB_WINDOWS.items():
                with zipfile.ZipFile(root / 'release' / name) as archive:
                    payloads[kind] = json.loads(archive.read('manifest.json'))['files']
            verify_demo_pairs(payloads)
            for kind, name in (('web-demo', 'axiom.wasm'), ('windows-demo', 'axiom.dll'),
                               ('web-demo', 'fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf')):
                with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'differ'):
                    verify_demo_pairs({**payloads, kind: {**payloads[kind], name: 'other'}})
            del payloads['web-demo']['demo-diagnostics.mjs']
            with self.assertRaisesRegex(ValueError, 'incomplete web-demo'):
                verify_demo_pairs(payloads)

    def test_standalone_native_sdk_rejects_font_payload(self):
        files = NATIVE_RESOURCES | {'README.md', 'include/axiom/native.h',
                                    'lib/arm64-v8a/libaxiom.so', 'assets/fonts/Example.ttf'}
        with self.assertRaisesRegex(ValueError, 'font payload'):
            validate_native_sdk_files('android-arm64-v8a', files)

    def test_rejects_internal_static_archives(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);(p/'runtime.lib').write_bytes(b'internal')
            with self.assertRaisesRegex(ValueError,'internal'):
                validate_native_payload(p)

    def test_requires_licenses_and_runtime_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)
            for name in ('bin/axiom.dll','lib/axiom.lib','include/axiom/api.h','include/axiom/axiom.hpp','lib/cmake/AxiomSDK/AxiomSDKConfig.cmake'):
                q=p/name;q.parent.mkdir(parents=True,exist_ok=True);q.write_bytes(b'consumer')
            with self.assertRaisesRegex(ValueError,'missing'):
                validate_native_payload(p)

    def package_native(self, root, *, build=71):
        return subprocess.run(
            [sys.executable, str(REPO / 'tools/release/consumer_package.py'),
             '--package-native', str(root / 'packages'), '--output', str(root / 'release'),
             '--revision', REVISION],
            text=True, capture_output=True, env={**os.environ, 'AXIOM_BUILD_NUMBER': str(build)},
        )

    def test_release_manifest_covers_existing_and_standalone_native_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            release = root / 'release'
            version = json.loads((REPO / 'sdk/version.json').read_text())['version']
            rn_package_fixtures(root / 'packages', version, 71)
            result = self.package_native(root)
            self.assertEqual(result.returncode, 0, result.stderr)
            for target, library in NATIVE_LIBRARIES.items():
                with zipfile.ZipFile(release / f'axiom-sdk-{target}.zip') as archive:
                    members = set(archive.namelist())
                    self.assertTrue(NATIVE_RESOURCES | {'include/axiom/native.h', library} <= members)
                    self.assertFalse({'package.json', 'src/specs/NativeAxiom.ts', 'AxiomAssets.bundle/axiom-font.otf'} & members)
                    if target == 'ios':
                        self.assertEqual(archive.read('axiom.xcframework/ios-arm64-simulator/axiom.framework/axiom'),
                                         b'ios-arm64-simulator')
                    elif target.startswith('android-'):
                        self.assertIn('android/src/main/java/dev/mostorm/axiom/AxiomAndroidSession.kt', members)
                        self.assertFalse(any('AxiomNativeModule' in name for name in members))
                        self.assertEqual({name for name in members if name.endswith('.so')}, {library})
                        self.assertEqual(archive.read(library), target.removeprefix('android-').encode())
            web_windows_archives(root, release, version, 71)
            verify_release(release, REVISION)
            record = json.loads((release / 'release.json').read_text())
            expected = set(WEB_WINDOWS) | {f'axiom-sdk-{target}.zip' for target in NATIVE_LIBRARIES}
            self.assertEqual(record['source_revision'], REVISION)
            self.assertEqual(record['sdk_version'], f'{version}.71')
            self.assertEqual(set(record['assets']), expected)
            sums = dict(line.split('  ', 1)[::-1] for line in (release / 'SHA256SUMS').read_text().splitlines())
            self.assertEqual(sums, {name: hashlib.sha256((release / name).read_bytes()).hexdigest() for name in expected})
            self.assertEqual(record['assets'], sums)

    def test_missing_native_archive_blocks_release(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            release = root / 'release'
            web_windows_archives(root, release, '1.3.4', 71)
            with self.assertRaisesRegex(ValueError, 'wrong consumer release assets'):
                verify_release(release, REVISION)
            self.assertFalse((release / 'release.json').exists())

    def test_native_staging_rejects_a_payload_that_differs_from_its_verified_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            version = json.loads((REPO / 'sdk/version.json').read_text())['version']
            rn_package_fixtures(root / 'packages', version, 71)
            write_file(root / 'packages/payload-android', 'native/android/lib/x86_64/libaxiom.so', b'wrong binary')
            result = self.package_native(root)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('native package file hash mismatch', result.stderr)
            self.assertFalse((root / 'release').exists())

    def test_same_revision_does_not_allow_cross_platform_version_or_build_mixing(self):
        version = json.loads((REPO / 'sdk/version.json').read_text())['version']
        for web_demo_identity in (('0.0.2', 71), (version, 72)):
            with self.subTest(web_demo_identity=web_demo_identity), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                release = root / 'release'
                rn_package_fixtures(root / 'packages', version, 71)
                result = self.package_native(root)
                self.assertEqual(result.returncode, 0, result.stderr)
                web_windows_archives(root, release, version, 71, web_demo_identity=web_demo_identity)
                with self.assertRaisesRegex(ValueError, 'versions differ'):
                    verify_release(release, REVISION)
                self.assertFalse((release / 'SHA256SUMS').exists())

if __name__=='__main__':unittest.main()
