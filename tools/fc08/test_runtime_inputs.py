import json
import shutil
import tempfile
import unittest
from pathlib import Path

from tools.fc08.check_runtime_inputs import ROOT, FIXTURES, check


class RuntimeInputs(unittest.TestCase):
    def test_clean_and_damaged_checkout(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            shutil.copytree(ROOT / FIXTURES, root / FIXTURES)
            record = Path('tests/fc08/corpus/wire/section-record.pb')
            (root / record).parent.mkdir(parents=True)
            shutil.copyfile(ROOT / record, root / record)
            check(root)
            manifest = root / FIXTURES / 'corpus-manifest.json'
            rows = json.loads(manifest.read_bytes())['variants']
            for name in [rows[0]['input']['path'], rows[-1]['expected']['path'],
                         FIXTURES + 'input-overlay.json', FIXTURES + 'corpus-manifest.json']:
                with self.subTest(name=name):
                    path = root / name
                    content = path.read_bytes()
                    path.unlink()
                    with self.assertRaisesRegex(ValueError, 'missing.*' + path.name):
                        check(root)
                    path.write_bytes(content + b'!')
                    with self.assertRaisesRegex(ValueError, 'SHA256.*' + path.name):
                        check(root)
                    path.write_bytes(content)
