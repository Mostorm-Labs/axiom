from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SELECTOR = Path(__file__).resolve().parents[2] / 'tools/axiom-cli/mcp/select_backend.py'


class SelectorTest(unittest.TestCase):
    def run_selector(self, *args, cwd=None, stdin=''):
        return subprocess.run([sys.executable, str(SELECTOR), *map(str, args)],
                              cwd=cwd, input=stdin, capture_output=True, text=True, timeout=5)

    def test_selection_is_explicit_and_requires_absolute_paths(self):
        self.assertNotEqual(self.run_selector('--', '--help').returncode, 0)
        self.assertNotEqual(self.run_selector('--backend', 'native', '--native-bin', 'axiom', '--').returncode, 0)
        self.assertNotEqual(self.run_selector('--backend', 'native', '--native-bin', '/missing', '--node', '/node', '--').returncode, 0)

    def test_exec_receives_only_selected_backend_and_never_falls_back(self):
        with tempfile.TemporaryDirectory() as temp:
            program = ('import sys\nprint(*sys.argv, sep="\\n")\n'
                       'print(sys.stdin.readline().strip())\nsys.exit(23)\n')
            (Path(temp) / 'mcp').write_text(program, encoding='utf-8')
            server = Path(temp) / 'server with space.py'
            server.write_text(program, encoding='utf-8')
            result = self.run_selector('--backend', 'native', '--native-bin', sys.executable,
                                       '--', '--flag', 'with space', cwd=temp, stdin='native stdio\n')
            self.assertEqual(result.returncode, 23)
            script, *received = result.stdout.splitlines()
            self.assertEqual(Path(script).name, 'mcp')
            self.assertEqual(received, ['--flag', 'with space', 'native stdio'])
            result = self.run_selector('--backend', 'typescript', '--node', sys.executable,
                                       '--typescript-server', server, '--', '--flag', stdin='typescript stdio\n')
            self.assertEqual(result.returncode, 23)
            self.assertEqual(result.stdout.splitlines(), [str(server), '--flag', 'typescript stdio'])
            missing = self.run_selector('--backend', 'native', '--native-bin', Path(temp) / 'missing',
                                        '--', '--flag')
            self.assertEqual(missing.returncode, 1)
            self.assertEqual(missing.stdout, '')
            self.assertIn('backend startup failed', missing.stderr)


if __name__ == '__main__':
    unittest.main()
