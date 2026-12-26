"""Native demo projects must remain ordinary, reproducible SDK consumers."""
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
import unittest
from unittest.mock import patch
from xml.etree import ElementTree as ET

ROOT = Path(__file__).resolve().parents[3]
HOSTS = ROOT / 'demos/react-native/hosts'


class DemoHosts(unittest.TestCase):
    def test_all_consumers_are_checked_in(self):
        for platform, project in {
            'android': 'android/app/src/main/java/com/axiomsdkconsumer/MainActivity.kt',
            'ios': 'ios/AxiomSdkConsumer.xcodeproj/project.pbxproj',
            'macos': 'macos/AxiomSdkConsumer.xcodeproj/project.pbxproj',
            'windows': 'windows/AxiomRNPhysical.sln',
            'web': 'main.tsx',
        }.items():
            with self.subTest(platform=platform):
                host = HOSTS / platform
                self.assertTrue((host / project).is_file(), project)
                spec = json.loads((host / 'package.json').read_text())
                self.assertTrue(spec['private'])
                lock = json.loads((host / 'package-lock.json').read_text())
                self.assertEqual(spec['dependencies'], lock['packages']['']['dependencies'])
                if platform == 'web':
                    continue
                from tools.release import rn_demo
                rn_demo.check_dependencies(host, platform)
                self.assertIn('@mostorm/axiom-react-native/demo', (host / 'index.js').read_text())
                packages = [name for name in spec['dependencies'] if name.startswith('@mostorm/')]
                self.assertCountEqual(packages, ['@mostorm/axiom-react-native',
                                                 '@mostorm/axiom-react-native-' + platform])
                self.assertNotIn('/Users/', (host / 'package-lock.json').read_text())
                self.assertFalse((host / 'example.tsx').exists())

    def test_local_dependency_consumers(self):
        from tools.release import rn_demo as demo
        for platform in demo.RN_TARGETS:
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as tmp:
                host = Path(tmp)
                shutil.copyfile(HOSTS / platform / 'package.json', host / 'package.json')
                lock = demo.read(HOSTS / platform / 'package-lock.json')
                lock['packages']['node_modules/' + demo.COMMON]['resolved'] = 'https://invalid.example'
                (host / 'package-lock.json').write_text(json.dumps(lock))
                with self.assertRaisesRegex(ValueError, 'remote'):
                    demo.check_dependencies(host, platform)
                (host / 'package-lock.json').unlink()
                with patch.object(demo, 'stage_local', side_effect=FileNotFoundError) as stage:
                    with self.assertRaises(FileNotFoundError):
                        demo.prepare_vendor(host, platform)
                    self.assertEqual({p.name for p in stage.call_args.args[1]}, demo.RN_TARGETS[platform])
                common, adapter = host / 'vendor/common', host / 'vendor/platform'
                demo.stage_react_native_sources(ROOT, common)
                adapter.mkdir()
                for target, suffix in ((common, ''), (adapter, '-' + platform)):
                    src = ROOT / ('sdk/react-native' + suffix) / 'package.json'
                    shutil.copyfile(src, target / 'package.json')
                # Real adapters have an include/axiom directory as well as the runtime.
                native = adapter / 'native'
                headers = native / (platform if platform in ('windows', 'android') else '') / 'include/axiom'
                headers.mkdir(parents=True)
                (headers / 'native.h').write_bytes(b'header')
                binaries = {
                    'windows': ['windows/bin/axiom.dll'],
                    'android': ['android/lib/arm64-v8a/libaxiom.so', 'android/lib/x86_64/libaxiom.so'],
                    'macos': ['macos/axiom.framework/axiom'],
                    'ios': ['apple/axiom.xcframework/ios-arm64/axiom.framework/axiom',
                            'apple/axiom.xcframework/ios-arm64-simulator/axiom.framework/axiom'],
                }[platform]
                for binary in binaries:
                    (native / binary).parent.mkdir(parents=True)
                    (native / binary).write_bytes(binary.encode())
                deps = {demo.COMMON: 'file:vendor/common', demo.COMMON + '-' + platform: 'file:vendor/platform'}
                (host / 'package.json').write_text(json.dumps(dict(private=True, dependencies=deps)))
                env = dict(PATH=os.environ['PATH'], HOME=tmp, NPM_CONFIG_USERCONFIG=str(host / 'empty'),
                           NPM_CONFIG_CACHE=str(host / 'cache'))
                for command in ('install', 'ci'):
                    subprocess.run([shutil.which('npm'), command, '--offline', '--ignore-scripts',
                                    '--legacy-peer-deps', '--install-links', '--no-audit', '--no-fund'],
                                   env=env, cwd=host, check=True, stdout=subprocess.DEVNULL)
                demo.check_installed(host, platform)
                subprocess.run(['node', '-e', 'require.resolve("@mostorm/axiom-react-native");'
                                'require.resolve("@mostorm/axiom-react-native/demo")'],
                               cwd=host, env=env, check=True)
                installed = host / 'node_modules' / (demo.COMMON + '-' + platform) / 'native'
                for binary in binaries:
                    path = installed / binary
                    path.write_bytes(b'changed')
                    with self.assertRaisesRegex(ValueError, 'differs'):
                        demo.check_installed(host, platform)
                    path.unlink()
                    path.mkdir()
                    with self.assertRaisesRegex(ValueError, 'Unsafe'):
                        demo.check_installed(host, platform)
                    path.rmdir()
                    path.write_bytes(binary.encode())
                if platform == 'android':
                    binary = binaries[1]
                    # One ABI is a supported local input, but both sets must match.
                    (native / binary).unlink()
                    (native / binary).parent.rmdir()
                    with self.assertRaises(ValueError):
                        demo.check_installed(host, platform)
                    (installed / binary).unlink()
                    (installed / binary).parent.rmdir()
                    demo.check_installed(host, platform)
                if platform == 'windows':
                    binary, = binaries
                    with patch.object(demo, 'sha256', side_effect=PermissionError):
                        with self.assertRaises(PermissionError):
                            demo.check_installed(host, platform)
                    (installed / binary).unlink()
                    (native / binary).unlink()
                    for tree in (native, installed):
                        (tree / 'axiom.dll').write_bytes(b'wrong location')
                    with self.assertRaises(FileNotFoundError):
                        demo.check_installed(host, platform)

    def test_reject_windows_reparse_point_before_descent(self):
        import stat
        from types import SimpleNamespace
        from tools.release import rn_demo as demo
        host = Path('host')
        junction = SimpleNamespace(st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT)
        with patch.object(Path, 'lstat', return_value=junction) as inspect:
            with self.assertRaisesRegex(ValueError, 'Unsafe'):
                demo._plain_path(host, host / 'node_modules' / demo.COMMON / 'package.json')
            inspect.assert_called_once()

    @unittest.skipIf(os.name == 'nt', 'symlink creation needs privileges on Windows')
    def test_reject_links_before_reading_sdk_files(self):
        from tools.release import rn_demo as demo
        with tempfile.TemporaryDirectory() as tmp:
            host = Path(tmp) / 'host'
            for package in (host / 'vendor/common', host / 'node_modules' / demo.COMMON):
                (package / 'src').mkdir(parents=True)
                (package / 'package.json').write_text('{}')
                (package / 'src/index.ts').write_bytes(b'fixture')
                (package / 'example.tsx').write_bytes(b'fixture')
            adapter = host / 'vendor/platform'
            (adapter / 'native/windows/bin').mkdir(parents=True)
            (adapter / 'native/windows/bin/axiom.dll').write_bytes(b'fixture')
            (adapter / 'package.json').write_text('{}')
            installed = host / 'node_modules' / (demo.COMMON + '-windows')
            shutil.copytree(adapter, installed)
            demo.check_installed(host, 'windows')
            for package in (adapter, installed):
                for path in (package / 'native/windows/bin/axiom.dll', package / 'native/windows/bin',
                             package / 'package.json', package):
                    with self.subTest(path=path.relative_to(host)):
                        outside = Path(tmp) / 'outside'
                        path.rename(outside)
                        path.symlink_to(outside, target_is_directory=outside.is_dir())
                        with self.assertRaisesRegex(ValueError, 'Unsafe'):
                            demo.check_installed(host, 'windows')
                        path.unlink()
                        outside.rename(path)
            alias = installed / 'native/windows/bin/axiom.dll'
            alias.rename(alias.with_suffix('.copy'))
            alias.symlink_to('axiom.copy')
            with self.assertRaisesRegex(ValueError, 'Unsafe'):
                demo.check_installed(host, 'windows')
            alias.unlink()
            alias.hardlink_to(adapter / 'native/windows/bin/axiom.dll')
            with self.assertRaisesRegex(ValueError, 'Unsafe'):
                demo.check_installed(host, 'windows')

    def test_platform_wiring(self):
        android = HOSTS / 'android/android'
        self.assertTrue((android / 'gradle/wrapper/gradle-wrapper.jar').is_file())
        manifest = ET.parse(android / 'app/src/main/AndroidManifest.xml')
        self.assertFalse(any('sharedUserId' in key for key in manifest.getroot().attrib))
        gradle = (android / 'app/build.gradle').read_text()
        self.assertNotIn('AccelerateDraw', gradle)
        self.assertIn('CanvasInputInstrumentation', gradle)
        self.assertIn('AXIOM_DEMO_DEBUG_KEYSTORE', gradle)
        self.assertNotIn('storePassword', gradle)
        ios = (HOSTS / 'ios/ios/AxiomSdkConsumer.xcodeproj/project.pbxproj').read_text()
        for source in ('AxiomDemoFiles.mm', 'AxiomDemoGlass.mm', 'AppDelegate.swift'):
            self.assertIn(source + ' in Sources', ios)
        self.assertNotIn('DEVELOPMENT_TEAM =', ios)
        for platform in ('ios', 'macos'):
            project = HOSTS / platform / platform / 'AxiomSdkConsumer.xcodeproj/project.pbxproj'
            phase = project.read_text().split('name = "Bundle React Native code and images";')[1].split('shellScript =')[0]
            self.assertIn('$(UNLOCALIZED_RESOURCES_FOLDER_PATH)/main.jsbundle', phase,
                          'Xcode must re-sign the app when only its JS changes')
        self.assertIn('react-native-macos', (HOSTS / 'macos/macos/Podfile').read_text())
        win = HOSTS / 'windows'
        proj = win / 'windows/AxiomRNPhysical/AxiomRNPhysical.vcxproj'
        includes = [el.get('Include') for el in ET.parse(proj).findall('.//{*}ClCompile') if el.get('Include')]
        self.assertTrue(any((proj.parent / s.replace(chr(92), '/')).resolve() == win / 'AxiomRNPhysical.cpp'
                            for s in includes))
        self.assertIn('AxiomDemo.targets', (win / 'build.ps1').read_text())

    def test_mismatched_packages_never_replace_current(self):
        from tools.release.rn_demo import stage_pair
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for p in ('common', 'android'):
                d = root / ('rn-' + p)
                d.mkdir()
                pkg = {'name':'@mostorm/axiom-react-native' + ('' if p == 'common' else '-' + p),
                       'version':'2.2.0', 'buildNumber':123}
                data = json.dumps(pkg).encode()
                (d/'package.json').write_bytes(data)
                manifest = {**pkg, 'sdk_version':'2.2.0.123', 'platform':p,
                    'source_revision':('1' if p == 'common' else '2') * 40,
                    'format':'axiom-react-native-' + ('common' if p == 'common' else 'platform') + '-v1',
                    'files':{'package.json':hashlib.sha256(data).hexdigest()}}
                (d/'manifest.json').write_text(json.dumps(manifest))
            current = root/'vendor'
            current.mkdir()
            (current/'previous').write_text('retained')
            with self.assertRaisesRegex(ValueError, 'revision'):
                stage_pair(root, 'android', current)
            self.assertTrue((current/'previous').exists())

    def test_ios_development_host_requires_both_apple_slices(self):
        from tools.release import rn_demo
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = rn_demo.read_identity(ROOT)
            installs = []
            for target in ('ios-arm64', 'ios-simulator-arm64'):
                dest = root / target
                files = {}
                for name in ('lib/axiom.framework/axiom', 'include/axiom/native.h'):
                    (dest / name).parent.mkdir(parents=True)
                    (dest / name).write_bytes(b'fixture')
                    files[name] = hashlib.sha256(b'fixture').hexdigest()
                (dest / 'native-manifest.json').write_text(json.dumps({
                    'format': 'axiom-native-development-v1', 'target': target,
                    'source_revision': '1' * 40, 'sdk_version': build['displayVersion'],
                    'files': files,
                }))
                installs.append(dest)
            with patch.object(rn_demo.subprocess, 'check_output', return_value='1' * 40), \
                 patch.object(rn_demo, 'copy_platform_payload', side_effect=lambda *args: args[3].mkdir()) as assemble:
                for install in installs:
                    with self.assertRaisesRegex(ValueError, 'both iOS'):
                        rn_demo.stage_local('ios', [install], root / 'common', root / 'adapter')
                rn_demo.stage_local('ios', installs, root / 'common', root / 'adapter')
                self.assertEqual(set(assemble.call_args.args[2]), {'ios-arm64', 'ios-simulator-arm64'})

    @unittest.skipIf(os.name == 'nt', 'macOS bundle symlinks')
    def test_flat_macos_framework_is_restored_once(self):
        from tools.release.rn_demo import restore_macos_framework
        with tempfile.TemporaryDirectory() as tmp:
            framework = Path(tmp) / 'axiom.framework'
            (framework/'Resources').mkdir(parents=True)
            (framework/'Resources/Info.plist').write_text('metadata')
            (framework/'axiom').write_text('binary')
            for _ in range(2):
                restore_macos_framework(framework)
                self.assertEqual((framework/'Versions/A/Resources/Info.plist').read_text(), 'metadata')
                self.assertTrue((framework/'axiom').is_symlink())
                self.assertEqual((framework/'axiom').read_text(), 'binary')
