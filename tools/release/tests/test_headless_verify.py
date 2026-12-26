import hashlib
import json
import tempfile
import unittest
from pathlib import Path

from tools.release.headless_verify import verify


class VerifyHeadlessTest(unittest.TestCase):
    def test_inventory_identity_and_tampering(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'host.js').write_bytes(b'host')
            identity = {'format':'axiom-headless-local-v1', 'platform':'macos-arm64',
                        'qualification':'NOT_QUALIFIED', 'dirty':False, 'source_revision':'a'*40,
                        'sdk_version':'2.11.0.0',
                        'files':{'host.js':hashlib.sha256(b'host').hexdigest()}}
            (root / 'HEADLESS-MANIFEST.json').write_text(json.dumps(identity))
            self.assertEqual(verify(root, 'a'*40, '2.11.0.0'), 1)
            with self.assertRaises(ValueError):
                verify(root, 'a'*40, '2.11.0.0', 'windows-x64')
            identity['platform'] = 'windows-x64'
            identity['windows_adapter_revision'] = 'c'*40
            (root / 'HEADLESS-MANIFEST.json').write_text(json.dumps(identity))
            with self.assertRaises(ValueError):
                verify(root, 'a'*40, '2.11.0.0', 'windows-x64')
            self.assertEqual(verify(root, 'a'*40, '2.11.0.0', 'windows-x64', 'c'*40), 1)
            identity['platform'] = 'macos-arm64'
            del identity['windows_adapter_revision']
            (root / 'HEADLESS-MANIFEST.json').write_text(json.dumps(identity))
            with self.assertRaises(ValueError):
                verify(root, 'b'*40, '2.11.0.0')
            (root / 'host.js').write_bytes(b'changed')
            with self.assertRaises(ValueError):
                verify(root, 'a'*40, '2.11.0.0')
            (root / 'host.js').write_bytes(b'host')
            (root / 'extra').write_bytes(b'extra')
            with self.assertRaises(ValueError):
                verify(root, 'a'*40, '2.11.0.0')


if __name__ == '__main__':
    unittest.main()
