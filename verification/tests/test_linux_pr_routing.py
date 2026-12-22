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
    def test_react_native_manual_preflight_requires_exact_main_revision(self):
        text = (ROOT / 'rn-sdk-release.yml').read_text().split('  preflight:\n', 1)[1].split('  select-native:', 1)[0]
        expression = re.search(r'runs-on:\s*>-\s*\$\{\{\s*(.*?)\s*\}\}', text, re.S).group(1)
        github = {'repository': 'Mostorm-Labs/axiom', 'event': {'repository': {'private': True}},
                  'event_name': 'workflow_dispatch', 'ref': 'refs/heads/main', 'sha': 'exact',
                  'actor': 'luckievan', 'triggering_actor': 'luckievan'}
        self.assertIn('linux-amd64-ci-01', evaluate(expression, github, inputs={'tag': 'exact'}))
        self.assertEqual('ubuntu-24.04', evaluate(expression, github, inputs={'tag': 'attacker'}))
        self.assertEqual('ubuntu-24.04', evaluate(expression, {**github, 'actor': 'other'}, inputs={'tag': 'exact'}))

    def test_all_routed_jobs_refuse_untrusted_sources(self):
        github = {'repository': 'Mostorm-Labs/axiom', 'event_name': 'pull_request', 'ref': 'refs/pull/192/merge',
                  'base_ref': 'main', 'sha': 'merge', 'actor': 'luckievan',
                  'triggering_actor': 'luckievan', 'event': {'repository': {'private': True},
                  'pull_request': {'base': {'sha': 'base'}, 'head': {'repo': {'full_name': 'Mostorm-Labs/axiom'}, 'sha': 'head'},
                                   'user': {'login': 'luckievan'}}}}
        count = 0
        for name in FILES:
            text = (ROOT / name).read_text()
            for match in re.finditer(r'runs-on:\s*(?:>-\s*)?\$\{\{\s*(.*?)\s*\}\}', text, re.S):
                expr = match.group(1)
                if 'linux-amd64-ci-01' not in expr:
                    continue
                count += 1
                with self.subTest(name=name, expr=expr):
                    self.assertIn('linux-amd64-ci-01', evaluate(expr, github))
                    fork = json.loads(json.dumps(github))
                    fork['event']['pull_request']['head']['repo']['full_name'] = 'attacker/axiom'
                    self.assertNotIn('linux-amd64-ci-01', evaluate(expr, fork))
                    stranger = {**github, 'actor': 'stranger'}
                    self.assertNotIn('linux-amd64-ci-01', evaluate(expr, stranger))
                    main = {**github, 'event_name': 'workflow_dispatch', 'ref': 'refs/heads/main'}
                    self.assertIn('linux-amd64-ci-01', evaluate(expr, main, inputs={'checkout_ref': '', 'accepted_ref': 'merge'}))
                    branch = {**main, 'ref': 'refs/heads/attacker'}
                    self.assertNotIn('linux-amd64-ci-01', evaluate(expr, branch))
                    if 'matrix.os' in expr:
                        windows = evaluate(expr, github, {'os': 'windows-2025', 'key': 'windows-x64-msvc-static'})
                        mac = evaluate(expr, github, {'os': 'macos-15', 'key': 'macos-arm64'})
                        if 'windows-ci-02' in expr:
                            self.assertIn('windows-ci-02', windows['labels'])
                            self.assertIn('macOS', mac['labels'])
                            self.assertEqual('windows-2025', evaluate(expr, fork, {'os': 'windows-2025'}))
                            self.assertEqual('macos-15', evaluate(expr, fork, {'os': 'macos-15'}))
                        else:
                            self.assertEqual('windows-2025', windows)
                    if 'inputs.accepted_ref' in expr:
                        self.assertNotIn('linux-amd64-ci-01', evaluate(expr, github, inputs={'accepted_ref': 'attacker'}))
                    if 'inputs.checkout_ref' in expr:
                        self.assertNotIn('linux-amd64-ci-01', evaluate(expr, github, inputs={'checkout_ref': 'attacker'}))
        self.assertGreaterEqual(count, 20)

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
        for job, following, name in [('protocol-candidate', 'identity', 'Verify tag is current main before checkout'),
                                     ('identity', 'browser-probe', 'Verify tag is current main before identity checkout')]:
            block = text.split('  ' + job + ':\n', 1)[1].split('  ' + following + ':\n', 1)[0]
            self.assertLess(block.index(name), block.index('uses: actions/checkout'))
            self.assertIn("main != os.environ['GITHUB_SHA']", block)
            self.assertNotIn('secrets.', block)

    def test_local_jobs_do_not_request_write_permissions_or_secrets(self):
        for name in (*FILES, 'rn-sdk-release.yml'):
            text = (ROOT / name).read_text()
            for block in re.split(r'(?=^  [a-z][a-z0-9-]*:\s*$)', text, flags=re.M):
                header = block.split('    steps:', 1)[0]
                if 'runs-on:' not in header or 'linux-amd64-ci-01' not in header:
                    continue
                with self.subTest(name=name, job=block.splitlines()[0]):
                    self.assertNotIn('actions: write', block)
                    self.assertNotIn('contents: write', block)
                    self.assertNotIn('packages: write', block)
                    self.assertNotIn('secrets.', block)


if __name__ == '__main__':
    unittest.main()
