import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

from tools.ci.test_mcp_sdk import extract_verified
from tools.release.version_identity import identity, manifest_identity

REVISION = 'a' * 40


class McpSdkArtifactTest(unittest.TestCase):
    def test_mcp_dependency_matches_sdk_identity_and_lock(self):
        root = Path(__file__).resolve().parents[2]
        version = json.loads((root / 'sdk/version.json').read_text())['version']
        package = json.loads((root / 'packages/axiom-mcp/package.json').read_text())
        lock = json.loads((root / 'packages/axiom-mcp/package-lock.json').read_text())
        self.assertEqual(package['dependencies']['@mostorm/axiom'], '^' + version)
        self.assertEqual(lock['packages']['']['dependencies']['@mostorm/axiom'], '^' + version)
        self.assertEqual(lock['packages']['node_modules/@mostorm/axiom']['version'], version)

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
