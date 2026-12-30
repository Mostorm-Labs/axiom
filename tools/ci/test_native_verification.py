import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import headless_native, install_android_ndk, verify_native_sdk
from tools.release import build_native_sdk, native_package
from tools.release.version_identity import read_identity


SHA = 'a' * 40
ENV = {'GITHUB_ACTIONS': 'true', 'GITHUB_EVENT_NAME': 'pull_request',
       'GITHUB_RUN_ID': '12', 'GITHUB_RUN_ATTEMPT': '2',
       'GITHUB_SHA': SHA, 'AXIOM_BUILD_NUMBER': '0'}


class AndroidNdkInstallTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.sdk = self.root / 'sdk'
        (self.sdk / 'licenses').mkdir(parents=True)
        (self.sdk / 'licenses/android-sdk-license').write_text('accepted')
        self.version = '27.2.12479018'

    def install(self):
        return install_android_ndk.install('sdkmanager', self.sdk, self.root, self.version)

    def stage(self, sdk, version):
        ndk = sdk / 'ndk' / self.version
        (ndk / 'build/cmake').mkdir(parents=True)
        (ndk / 'build/cmake/android.toolchain.cmake').touch()
        (ndk / 'source.properties').write_text('Pkg.Revision = ' + version)
        return ndk

    @patch('tools.ci.install_android_ndk.subprocess.run')
    def test_isolated_retry_only_for_locked_ndk_zip(self, run):
        calls = []

        def manager(args, **kwargs):
            calls.append(args)
            self.assertEqual(args[-1], 'ndk;' + self.version)
            if len(calls) == 1:
                return subprocess.CompletedProcess(args, 1, install_android_ndk.ZIP_ERROR)
            sdk = Path(args[1].removeprefix('--sdk_root='))
            self.assertNotEqual(sdk, self.sdk)
            self.assertFalse((sdk / 'ndk').exists())
            self.assertEqual((sdk / 'licenses/android-sdk-license').read_text(), 'accepted')
            self.assertTrue(kwargs['check'])
            self.assertEqual(kwargs['env']['ANDROID_USER_HOME'], str(sdk.parent / 'user'))
            self.stage(sdk, self.version)

        run.side_effect = manager
        original = self.stage(self.sdk, 'partial')
        self.assertNotEqual(self.install(), original)
        self.assertEqual(len(calls), 2)
        self.assertTrue(original.exists())

    @patch('tools.ci.install_android_ndk.subprocess.run')
    def test_no_retry_on_other_errors_or_bad_install(self, run):
        for message in ('checksum mismatch', 'license rejected',
                        install_android_ndk.ZIP_ERROR.replace(self.version, 'other')):
            run.return_value = subprocess.CompletedProcess([], 1, message)
            with self.assertRaises(subprocess.CalledProcessError):
                self.install()
        run.return_value = subprocess.CompletedProcess([], 0, '')
        ndk = self.stage(self.sdk, 'wrong')
        with self.assertRaises(ValueError):
            self.install()
        (ndk / 'source.properties').write_text('Pkg.Revision = ' + self.version)
        self.assertEqual(self.install(), ndk)
        with self.assertRaises(ValueError):
            install_android_ndk.install('sdkmanager', self.sdk, self.root, 'other')
        self.assertEqual(run.call_count, 5)

    @patch('tools.ci.install_android_ndk.subprocess.run')
    def test_second_failure_propagates(self, run):
        run.side_effect = [subprocess.CompletedProcess([], 1, install_android_ndk.ZIP_ERROR),
                           subprocess.CalledProcessError(1, 'sdkmanager')]
        with self.assertRaises(subprocess.CalledProcessError):
            self.install()
        self.assertEqual(run.call_count, 2)


class NativeVerificationTest(unittest.TestCase):
    def test_headless_signs_only_a_fresh_copy_of_the_matching_install(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            out = root / 'out'

            def install(target, build, output, ndk):
                framework = output / 'lib/axiom.framework'
                (framework / 'Versions/A').mkdir(parents=True)
                (framework / 'Versions/A/axiom').write_bytes(b'original')
                (framework / 'axiom').symlink_to('Versions/A/axiom')

            with patch.object(verify_native_sdk.subprocess, 'check_output', return_value=SHA), \
                    patch.object(verify_native_sdk, '_compile_install', side_effect=install):
                evidence = verify_native_sdk.verify('macos-arm64', ENV, root)
            path = out / 'ci-native-evidence-macos-arm64.json'
            binary = Path('lib/axiom.framework/axiom')
            source = out / 'ci-native-install-macos-arm64'
            with patch.object(headless_native, 'sign_macos_development_framework') as sign:
                path.unlink()
                with self.assertRaises(FileNotFoundError):
                    headless_native.prepare(out, ENV)
                for key in ('run_id', 'run_attempt', 'target', 'source_revision', 'format', 'qualification'):
                    path.write_text(json.dumps(evidence | {key: 'wrong'}))
                    with self.assertRaisesRegex(ValueError, 'identity'):
                        headless_native.prepare(out, ENV)
                path.write_text(json.dumps(evidence))
                link = source / 'alias'
                for target in (source / binary, Path('..') / source.name / binary):
                    link.symlink_to(target)
                    with self.assertRaisesRegex(ValueError, 'link'):
                        headless_native.prepare(out, ENV)
                    link.unlink()
                sign.assert_not_called()
                sign.side_effect = lambda dest: (dest / binary).write_bytes(b'signed')
                self.assertEqual(headless_native.prepare(out, ENV), f'12:{SHA}:2')
                sign.assert_called_once_with(out / 'headless-sdk')
                self.assertEqual((source / binary).read_bytes(), b'original')
                self.assertEqual((out / 'headless-sdk' / binary).read_bytes(), b'signed')
                self.assertEqual(json.loads(path.read_text()), evidence)
                with self.assertRaises(FileExistsError):
                    headless_native.prepare(out, ENV)
                (out / 'headless-sdk').rename(out / 'previous')
                (source / binary).write_bytes(b'tampered')
                with self.assertRaisesRegex(ValueError, 'differs'):
                    headless_native.prepare(out, ENV)
                sign.assert_called_once()

    def test_retry_produces_evidence_but_no_packagable_provenance(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            version = read_identity(verify_native_sdk.REPO, {})['version']

            def compile_install(target, directory, output, ndk):
                output.mkdir(parents=True)
                binary = native_package.PLATFORMS[target][1]
                for name in (binary, 'include/axiom/native.h', 'licenses/skia/Skia.txt',
                             'licenses/semantic/Protobuf.txt', 'share/axiom-native/version.json'):
                    file = output / name
                    file.parent.mkdir(parents=True, exist_ok=True)
                    file.write_text(json.dumps({'version': version, 'buildNumber': 0}))

            with patch.object(verify_native_sdk.subprocess, 'check_output', return_value=SHA + '\n'), \
                    patch.object(verify_native_sdk, '_compile_install', side_effect=compile_install), \
                    patch.dict(os.environ, {'AXIOM_BUILD_NUMBER': '0'}):
                evidence = verify_native_sdk.verify('ios-arm64', ENV, repo)
                self.assertEqual(evidence['run_attempt'], '2')
                self.assertEqual(evidence['source_revision'], SHA)
                output = repo / 'out/ci-native-install-ios-arm64'
                self.assertFalse((output / 'native-manifest.json').exists())
                with self.assertRaisesRegex(ValueError, 'provenance is required'):
                    native_package.validate_install(output, 'ios-arm64', version, SHA)
                self.assertEqual(json.loads((repo / 'out/ci-native-evidence-ios-arm64.json').read_text()), evidence)

    def test_windows_exports_match_public_declarations(self):
        import re
        from verification.sdk_windows_dll.run_external import verify_exports
        header = (verify_native_sdk.REPO / 'sdk/windows/include/axiom/api.h').read_text()
        exports = re.findall(r'^AXIOM_API\s+\w+\s+(axiom_\w+)\s*\(', header, re.MULTILINE)
        verify_exports(exports)
        for bad in (exports + [exports[0]], exports + ['unexpected'],
                    [name for name in exports if name != 'axiom_import_legacy_json']):
            with self.assertRaises(RuntimeError):
                verify_exports(bad)

    def test_main_build_zero_only(self):
        env = dict(ENV, GITHUB_EVENT_NAME='push', GITHUB_REF='refs/heads/main',
                   GITHUB_REPOSITORY='Mostorm-Labs/axiom')
        self.assertTrue(verify_native_sdk.unqualified_check(env))
        for change in [dict(GITHUB_REF='refs/tags/v1.2.3'), dict(GITHUB_REPOSITORY='fork/axiom'),
                       dict(AXIOM_BUILD_NUMBER='1'), dict(GITHUB_EVENT_NAME='workflow_dispatch')]:
            self.assertFalse(verify_native_sdk.unqualified_check({**env, **change}))

    def test_sdk_regression_build_zero(self):
        sha = 'a' * 40
        prefix = 'Mostorm-Labs/axiom/.github/workflows/'
        for event, actor, ref, workflow in [
            ('push', 'luckievan', 'refs/tags/v1.2.3', 'sdk-preview-release'),
            ('workflow_dispatch', 'luckievan', 'refs/tags/v1.2.3', 'sdk-preview-release'),
            ('workflow_dispatch', 'github-actions[bot]', 'refs/heads/main', 'main-local-mac'),
            ('workflow_dispatch', 'github-actions[bot]', 'refs/heads/main', 'main-local-win'),
        ]:
            env = dict(ENV, GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY='Mostorm-Labs/axiom',
                       GITHUB_EVENT_NAME=event, GITHUB_ACTOR=actor, GITHUB_REF=ref, GITHUB_SHA=sha,
                       GITHUB_WORKFLOW_REF=prefix + workflow + '.yml@' + ref,
                       AXIOM_REGRESSION_SHA=sha, GITHUB_RUN_ATTEMPT='1')
            self.assertTrue(verify_native_sdk.unqualified_check(env))
            for field in ['GITHUB_SHA', 'GITHUB_RUN_ATTEMPT', 'GITHUB_ACTOR', 'GITHUB_WORKFLOW_REF',
                          'AXIOM_BUILD_NUMBER', 'AXIOM_REGRESSION_SHA', 'GITHUB_REPOSITORY_ID']:
                self.assertFalse(verify_native_sdk.unqualified_check(dict(env, **{field: '2'})))

    def test_pr_identity_is_required_before_compilation(self):
        invalid = [dict(GITHUB_EVENT_NAME='push'), dict(GITHUB_EVENT_NAME='workflow_dispatch'),
                   dict(GITHUB_ACTIONS='false'), dict(AXIOM_BUILD_NUMBER='1'),
                   dict(GITHUB_RUN_ID='0'), dict(GITHUB_RUN_ATTEMPT='0'), dict(GITHUB_SHA='b' * 40)]
        with tempfile.TemporaryDirectory() as temp, \
                patch.object(verify_native_sdk.subprocess, 'check_output', return_value=SHA + '\n'), \
                patch.object(verify_native_sdk, '_compile_install') as compile_install:
            for change in invalid:
                with self.subTest(change=change), self.assertRaises(ValueError):
                    verify_native_sdk.verify('ios-arm64', {**ENV, **change}, Path(temp))
            compile_install.assert_not_called()

    def test_rejects_unexpected_publishable_provenance(self):
        def compile_install(target, directory, output, ndk):
            output.mkdir(parents=True)
            (output / 'native-manifest.json').write_text('{}')

        with tempfile.TemporaryDirectory() as temp, \
                patch.object(verify_native_sdk.subprocess, 'check_output', return_value=SHA + '\n'), \
                patch.object(verify_native_sdk, '_compile_install', side_effect=compile_install):
            with self.assertRaisesRegex(ValueError, 'must not produce publishable provenance'):
                verify_native_sdk.verify('ios-arm64', ENV, Path(temp))
            self.assertFalse((Path(temp) / 'out/ci-native-evidence-ios-arm64.json').exists())

    def test_production_build_still_rejects_retry(self):
        with tempfile.TemporaryDirectory() as temp, \
                patch.dict(os.environ, {'GITHUB_RUN_ATTEMPT': '2'}), \
                patch.object(build_native_sdk, '_compile_install') as compile_install:
            with self.assertRaisesRegex(ValueError, 'new workflow run'):
                build_native_sdk.build('ios-arm64', Path(temp) / 'build', Path(temp) / 'install')
            compile_install.assert_not_called()

    def test_workflow_separates_pr_evidence_from_production_provenance(self):
        workflow = (verify_native_sdk.REPO / '.github/workflows/ci-native.yml').read_text()
        self.assertIn("if: (github.event_name == 'pull_request' || github.event_name == 'push' || inputs.regression_sha != '')", workflow)
        self.assertIn('python tools/ci/verify_native_sdk.py "$TARGET"', workflow)
        self.assertIn("if: github.event_name != 'pull_request'", workflow)
        self.assertIn('python tools/release/build_native_sdk.py --target "$TARGET"', workflow)
        self.assertIn("if: success() && (github.event_name == 'pull_request' || github.event_name == 'push' || inputs.regression_sha != '')", workflow)
        self.assertIn('path: out/ci-native-evidence-${{ matrix.target }}.json', workflow)
        self.assertIn("if: always() && github.event_name != 'pull_request'", workflow)
        self.assertIn('path: out/install-${{ matrix.target }}/native-manifest.json', workflow)


if __name__ == '__main__':
    unittest.main()
