import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SELECTOR = Path(__file__).resolve().parents[2] / 'tools/axiom-cli/mcp/select_backend.py'


class SelectorTest(unittest.TestCase):
    def run_selector(self, *args):
        return subprocess.run([sys.executable, str(SELECTOR), *map(str, args)],
                              capture_output=True, text=True, timeout=5)

    def test_selection_is_explicit_and_requires_absolute_paths(self):
        self.assertNotEqual(self.run_selector('--', '--help').returncode, 0)
        self.assertNotEqual(self.run_selector('--backend', 'native', '--native-bin', 'axiom', '--').returncode, 0)
        self.assertNotEqual(self.run_selector('--backend', 'native', '--native-bin', '/missing', '--node', '/node', '--').returncode, 0)

    def test_exec_receives_only_selected_backend_and_never_falls_back(self):
        with tempfile.TemporaryDirectory() as temp:
            marker = Path(temp) / 'other-ran'
            if os.name == 'nt':
                fake = Path(temp) / 'fake.cmd'
                fake.write_text(
                    f'@"{sys.executable}" -c "import sys; [print(a) for a in sys.argv[1:]]; sys.exit(23)" %*\r\n',
                    encoding='utf-8',
                )
            else:
                fake = Path(temp) / 'fake'
                fake.write_text('#!/bin/sh\nprintf "%s\\n" "$@"\nexit 23\n')
                fake.chmod(0o700)
            result = self.run_selector('--backend', 'native', '--native-bin', fake, '--', '--flag')
            self.assertEqual(result.returncode, 23)
            self.assertEqual(result.stdout.splitlines(), ['mcp', '--flag'])
            result = self.run_selector('--backend', 'typescript', '--node', fake,
                                       '--typescript-server', marker, '--', '--flag')
            self.assertEqual(result.returncode, 23)
            self.assertEqual(result.stdout.splitlines(), [str(marker), '--flag'])
            self.assertFalse(marker.exists())
            self.assertNotEqual(self.run_selector('--backend', 'native', '--native-bin',
                                                  Path(temp) / 'missing', '--').returncode, 0)
            self.assertFalse(marker.exists())


if __name__ == '__main__':
    unittest.main()
