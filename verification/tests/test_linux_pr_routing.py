"""Verify actual routing expressions and reusable checkout boundaries."""
import json
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2] / '.github/workflows'
FILES = ('build-environment-contract.yml', 'g0-pr-ci-dag.yml', 'g1-semantic-codec.yml',
         'semantic-sdk-consumer-validation.yml', 'semantic-sdk-producer-contract.yml',
         'semantic-sdk-producer.yml', 'sdk-preview-release.yml')


def evaluate(expression, github, matrix=None, inputs=None):
    source = ('const [github,matrix,inputs,vars]=JSON.parse(process.argv[1]);'
              'const fromJSON=JSON.parse,toJSON=JSON.stringify,startsWith=(a,b)=>a.startsWith(b);'
              'console.log(JSON.stringify(' + expression + '));')
    return json.loads(subprocess.check_output(['node', '-e', source,
        json.dumps([github, matrix or {'os': 'ubuntu-24.04'}, inputs or {'checkout_ref': '', 'accepted_ref': 'base'}, {}])], text=True))


class LinuxPrRoutingTest(unittest.TestCase):
    def test_all_linux_routes_are_hosted(self):
        for path in ROOT.glob('*.yml'):
            text = path.read_text()
            with self.subTest(workflow=path.name):
                self.assertNotIn('linux-amd64-ci-01', text)
                self.assertNotIn('linux-python.sh', text)

    def test_matrix_routes_are_hosted_for_public_repositories(self):
        github = {'repository': 'Mostorm-Labs/axiom', 'event_name': 'pull_request',
                  'ref': 'refs/pull/199/merge', 'base_ref': 'main', 'sha': 'merge',
                  'actor': 'luckievan', 'triggering_actor': 'luckievan',
                  'event': {'repository': {'private': False}, 'pull_request': {
                      'base': {'sha': 'base'}, 'head': {'repo': {'full_name': 'Mostorm-Labs/axiom'}, 'sha': 'head'},
                      'user': {'login': 'luckievan'}}}}
        count = 0
        for name in FILES:
            for expr in re.findall(r'runs-on:\s*\$\{\{\s*(.*?)\s*\}\}', (ROOT / name).read_text()):
                if 'matrix.os' not in expr or 'fromJSON' not in expr:
                    continue
                count += 1
                for os_name, key in [('ubuntu-24.04', 'linux-x86_64'), ('windows-2025', 'windows-x64-msvc-static'), ('macos-15', 'macos-arm64')]:
                    self.assertEqual(os_name, evaluate(expr, github, {'os': os_name, 'key': key}))
        self.assertGreaterEqual(count, 3)

    def test_consumer_preserves_real_macos_architecture(self):
        text = (ROOT / 'semantic-sdk-consumer-validation.yml').read_text()
        github = {'repository': 'Mostorm-Labs/axiom', 'event_name': 'pull_request',
                  'ref': 'refs/pull/192/merge', 'base_ref': 'main', 'sha': 'merge',
                  'actor': 'luckievan', 'triggering_actor': 'luckievan',
                  'event': {'repository': {'private': True}, 'pull_request': {
                      'head': {'repo': {'full_name': 'Mostorm-Labs/axiom'}, 'sha': 'head'},
                      'user': {'login': 'luckievan'}}}}
        for job, next_job in [('native', 'cross'), ('cross', 'result')]:
            block = text.split('  ' + job + ':\n', 1)[1].split('  ' + next_job + ':\n', 1)[0]
            expr = re.search(r'runs-on:\s*\$\{\{\s*(.*?)\s*\}\}', block).group(1)
            self.assertEqual('macos-15-intel', evaluate(expr, github, {'os': 'macos-15-intel', 'key': 'macos-x64'}))
            keys = ['macos-arm64'] if job == 'native' else ['ios-arm64', 'ios-simulator-arm64']
            for key in keys:
                self.assertIn('ARM64', evaluate(expr, github, {'os': 'macos-15', 'key': key})['labels'])
                self.assertEqual('macos-15', evaluate(expr, {**github, 'actor': 'other'}, {'os': 'macos-15', 'key': key}))

    def test_consumer_windows_worker_extracts_verified_llvm_without_system_install(self):
        text = (ROOT / 'semantic-sdk-consumer-validation.yml').read_text()
        step = text.split('      - name: Install pinned Windows LLVM\n', 1)[1].split('      - name:', 1)[0]
        self.assertIn('python tools/bootstrap_deps.py --windows-llvm', step)
        local = step.split("if ($env:RUNNER_NAME -eq 'windows-ci-02') {", 1)[1].split('} else {', 1)[0]
        self.assertIn('7z.exe', local)
        self.assertIn('clang version 22\\.1\\.8', local)
        self.assertNotIn('Start-Process', local)

    def test_tag_jobs_verify_main_before_checkout(self):
        text = (ROOT / 'sdk-preview-release.yml').read_text()
        for job, following, name in [('identity', 'browser-probe', 'Verify tag is current main before identity checkout')]:
            block = text.split('  ' + job + ':\n', 1)[1].split('  ' + following + ':\n', 1)[0]
            self.assertLess(block.index(name), block.index('uses: actions/checkout'))
            self.assertIn("main != os.environ['GITHUB_SHA']", block)
            self.assertNotIn('secrets.', block)



if __name__ == '__main__':
    unittest.main()
