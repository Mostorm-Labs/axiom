import hashlib
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.ci.test_mcp_sdk import check_dependency, extract_verified, install_headless
from tools.release.version_identity import identity, manifest_identity

REVISION = 'a' * 40


class McpSdkArtifactTest(unittest.TestCase):
    def test_mcp_dependency_matches_sdk_identity_and_lock(self):
        root = Path(__file__).resolve().parents[2]
        version = json.loads((root / 'sdk/version.json').read_text())['version']
        package = json.loads((root / 'packages/axiom-mcp/package.json').read_text())
        lock = json.loads((root / 'packages/axiom-mcp/package-lock.json').read_text())
        check_dependency(package['dependencies']['@mostorm/axiom'], lock['packages'], version)

    def test_unchanged_mcp_lock_accepts_a_new_sdk_patch_only(self):
        locked = {'': {'dependencies': {'@mostorm/axiom': '^2.6.5'}},
                  'node_modules/@mostorm/axiom': {'version': '2.6.5'}}
        check_dependency('^2.6.5', locked, '2.6.6')
        for value in ('2.6.4', '3.0.0', '2.7.0', '2.6.5-beta'):
            with self.assertRaises(ValueError):
                check_dependency('^2.6.5', locked, value)
        with self.assertRaises(ValueError):
            check_dependency('^2.6.6', locked, '2.6.6')

    def test_same_run_receipt(self):
        from tools.ci.web_receipt import receipt, verify
        with tempfile.TemporaryDirectory() as temp:
            archive = Path(temp) / 'sdk.zip'
            archive.write_bytes(b'original')
            expected = receipt(archive, '42', REVISION, 2)
            for attempt in (2, 3):
                verify(archive, expected, '42', REVISION, attempt)
            for invalid in ('', expected.replace('42:', '41:', 1), expected.replace(REVISION, 'other'),
                            expected.replace(':2:', ':0:'), expected.replace(':2:', ':4:')):
                with self.assertRaises(ValueError):
                    verify(archive, invalid, '42', REVISION, 3)
            archive.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                verify(archive, expected, '42', REVISION, 2)

    def archive(self, root, *, revision=REVISION, content=b'ok', digest=None, extra=None):
        archive = root / 'sdk.zip'
        package = json.dumps({'name': '@mostorm/axiom', 'version': '2.6.0', 'buildNumber': 0}).encode()
        files = {'package.json': package, 'axiom.mjs': content}
        manifest = {'kind': 'js-sdk', 'source_revision': revision,
                    **manifest_identity(identity('2.6.0', 0)),
                    'files': {n: hashlib.sha256(v).hexdigest() for n, v in files.items()}}
        if digest is not None:
            manifest['files']['axiom.mjs'] = digest
        with zipfile.ZipFile(archive, 'w') as z:
            for name, data in files.items(): z.writestr(name, data)
            z.writestr('manifest.json', json.dumps(manifest))
            if extra: z.writestr(extra, b'bad')
        return archive

    @patch('tools.ci.test_mcp_sdk.validate_js_features')
    @patch('tools.ci.test_mcp_sdk.read_identity', return_value=identity('2.6.0', 0))
    def test_install_sdk_strips_github_actions_and_axiom_credentials(self, _identity, _features):
        from tools.ci.test_mcp_sdk import install_sdk
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            temp = root / 'tmp'
            sdk = root / 'sdk'
            consumer = root / 'mcp'
            for folder in (temp, sdk, consumer):
                folder.mkdir()
            metadata = {'name': '@mostorm/axiom', 'version': '2.6.0', 'buildNumber': 0}
            package = {'name': 'consumer', 'version': '1.0.0', 'dependencies': {'@mostorm/axiom': '^2.6.0'}}
            lock = {'lockfileVersion': 3, 'packages': {'': package, 'node_modules/@mostorm/axiom': {'version': '2.6.0'}}}
            (consumer / 'package.json').write_text(json.dumps(package))
            (consumer / 'package-lock.json').write_text(json.dumps(lock))
            poison = {
                'GH_TOKEN': 'ghp_leaked', 'GITHUB_TOKEN': 'ghs_leaked', 'READ_TOKEN': 'read_leaked',
                'NODE_AUTH_TOKEN': 'npm_leaked', 'NPM_TOKEN': 'npm_leaked2',
                'ACTIONS_RUNTIME_TOKEN': 'rt_leaked', 'ACTIONS_ID_TOKEN_REQUEST_TOKEN': 'oidc_leaked',
                'GITHUB_ENV': '/tmp/env', 'GITHUB_OUTPUT': '/tmp/out', 'GITHUB_PATH': '/tmp/path',
                'GITHUB_STEP_SUMMARY': '/tmp/sum', 'GITHUB_STATE': '/tmp/state',
                'AXIOM_STORE_TOKEN': 'store_leaked', 'AXIOM_NPM_TOKEN': 'axiom_npm',
                'AXIOM_SEALED_IDENTITY': 'AGE-SECRET-KEY-1TEST', 'AXIOM_XFER_2110_TEST': 'xfer',
                'WECOM_ROBOTS_KEY': 'wecom_leaked', 'NPM_CONFIG_ALWAYS_AUTH': 'true',
                'GITHUB_EVENT_NAME': 'pull_request',
            }
            seen_envs = []

            def fake_run(cmd, *, cwd, env, check):
                seen_envs.append((cmd[:2], dict(env)))
                if cmd[:2] == ['npm', 'pack']:
                    (temp / 'mostorm-axiom-2.6.0.tgz').write_bytes(b'tgz')
                elif cmd[:2] == ['npm', 'ci']:
                    target = consumer / 'node_modules/@mostorm/axiom'
                    target.mkdir(parents=True)
                    (target / 'package.json').write_text(json.dumps(metadata))

            with patch.dict(os.environ, poison), patch('tools.ci.test_mcp_sdk.subprocess.run', side_effect=fake_run):
                returned_env = install_sdk(temp, sdk, metadata, consumer)
            self.assertEqual(len(seen_envs), 3)
            for label, sub_env in [*seen_envs, ('returned', returned_env)]:
                for secret in (k for k in poison if k != 'GITHUB_EVENT_NAME'):
                    self.assertNotIn(secret, sub_env, f'{secret} leaked to {label}')
                self.assertEqual(sub_env.get('GITHUB_EVENT_NAME'), 'pull_request')
                self.assertEqual(sub_env.get('npm_config_registry'), 'https://registry.npmjs.org/')

    @patch('tools.ci.test_mcp_sdk.validate_js_features')
    @patch('tools.ci.test_mcp_sdk.read_identity', return_value=identity('2.6.0', 0))
    def test_headless_installs_only_the_verified_sdk_without_editing_the_checkout(self, _identity, _features):
        from tools.ci.web_receipt import receipt
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / 'packages/axiom-mcp'
            source.mkdir(parents=True)
            package = {'name': 'consumer', 'version': '1.0.0', 'dependencies': {'@mostorm/axiom': '^2.6.0'}}
            lock = {'lockfileVersion': 3, 'packages': {'': package, 'node_modules/@mostorm/axiom': {'version': '2.6.0'}}}
            manifest = source / 'package.json'
            locked = source / 'package-lock.json'
            manifest.write_text(json.dumps(package))
            locked.write_text(json.dumps(lock))
            archive = self.archive(root)
            expected = receipt(archive, '42', REVISION, 1)
            context = dict(HOME=directory, GITHUB_SHA=REVISION, GITHUB_RUN_ID='42', GITHUB_RUN_ATTEMPT='2',
                           WEB_RECEIPT=expected)
            with patch('tools.ci.test_mcp_sdk.ROOT', root), patch.dict(os.environ, context):
                with patch('tools.ci.test_mcp_sdk.subprocess.run') as npm:
                    for invalid in ('', receipt(archive, '41', REVISION, 1), receipt(archive, '42', 'b' * 40, 1),
                                    receipt(archive, '42', REVISION, 3), expected[:-1] + 'x'):
                        with patch.dict(os.environ, WEB_RECEIPT=invalid), self.assertRaises(ValueError):
                            install_headless(archive)
                    locked.write_text(json.dumps(lock).replace('"2.6.0"', '"2.5.0"'))
                    with self.assertRaisesRegex(ValueError, 'dependency'):
                        install_headless(archive)
                    locked.write_text(json.dumps(lock))
                    npm.assert_not_called()
                install_headless(archive)
                self.assertEqual((source / 'node_modules/@mostorm/axiom/axiom.mjs').read_bytes(), b'ok')
                self.assertEqual(manifest.read_text(), json.dumps(package))
                self.assertEqual(locked.read_text(), json.dumps(lock))
                with self.assertRaisesRegex(ValueError, 'clean'):
                    install_headless(archive)

    @patch('tools.ci.test_mcp_sdk.validate_js_features')
    @patch('tools.ci.test_mcp_sdk.read_identity', return_value=identity('2.6.0', 0))
    def test_artifact_revision_hash_and_safe_paths_are_required(self, _identity, _features):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            target = root / 'out'
            target.mkdir()
            extract_verified(self.archive(root), REVISION, target)
            with self.assertRaisesRegex(ValueError, 'revision'):
                extract_verified(self.archive(root, revision='b' * 40), REVISION, target)
            with self.assertRaisesRegex(ValueError, 'digest'):
                extract_verified(self.archive(root, digest='0' * 64), REVISION, target)
            with self.assertRaisesRegex(ValueError, 'unsafe'):
                extract_verified(self.archive(root, extra='../escape'), REVISION, target)


if __name__ == '__main__':
    unittest.main()
