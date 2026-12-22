"""Linux CI remains GitHub-hosted; private-only local routes preserve platform checks."""
import json
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2] / '.github/workflows'


def evaluate(expression, github, matrix, inputs):
    source = ('const [github,matrix,inputs,vars]=JSON.parse(process.argv[1]);'
              'const fromJSON=JSON.parse,toJSON=JSON.stringify;'
              'console.log(JSON.stringify(' + expression + '));')
    return json.loads(subprocess.check_output(['node', '-e', source,
        json.dumps([github, matrix, inputs, {}])], text=True))


class HostedLinuxRoutingTest(unittest.TestCase):
    def test_no_linux_self_hosted_route_or_helper(self):
        for path in ROOT.glob('*.yml'):
            text = path.read_text()
            with self.subTest(workflow=path.name):
                self.assertNotIn('linux-amd64-ci-01', text)
                self.assertNotIn('linux-python.sh', text)
                self.assertNotRegex(text, r'\[\s*["\']?self-hosted["\']?\s*,\s*["\']?Linux')
        self.assertFalse((ROOT.parent / 'routing/linux-python.sh').exists())

    def test_public_pull_requests_do_not_use_local_platform_runners(self):
        github = {'repository': 'Mostorm-Labs/axiom', 'event_name': 'pull_request',
                  'ref': 'refs/pull/192/merge', 'base_ref': 'main', 'sha': 'merge',
                  'actor': 'luckievan', 'triggering_actor': 'luckievan',
                  'event': {'repository': {'private': False}, 'pull_request': {
                      'head': {'repo': {'full_name': 'Mostorm-Labs/axiom'}, 'sha': 'head'},
                      'user': {'login': 'luckievan'}}}}
        for name, jobs in [('build-environment-contract.yml', ['sdk-infrastructure']),
                           ('semantic-sdk-producer-contract.yml', ['runtime-discovery']),
                           ('semantic-sdk-consumer-validation.yml', ['native', 'cross'])]:
            text = (ROOT / name).read_text()
            for job in jobs:
                block = re.split(r'\n  (?=[a-z][a-z0-9-]*:\s*\n)', text.split('\n  '+job+':\n', 1)[1], maxsplit=1)[0]
                expression = re.search(r'runs-on:\s*\$\{\{\s*(.*?)\s*\}\}', block).group(1)
                for os, key in [('ubuntu-24.04','linux-x86_64'),('windows-2025','windows-x64-msvc-static'),('macos-15','macos-arm64'),('macos-15-intel','macos-x64'),('macos-15','ios-arm64')]:
                    with self.subTest(workflow=name, job=job, os=os, key=key):
                        self.assertEqual(os, evaluate(expression, github, {'os':os,'key':key}, {'checkout_ref':''}))
        text=(ROOT/'sdk-preview-release.yml').read_text()
        identity=text.split('  identity:\n',1)[1].split('  browser-probe:\n',1)[0]
        self.assertIn('github.event.repository.private', identity)

    def test_consumer_keeps_x64_and_portable_windows_llvm(self):
        text=(ROOT/'semantic-sdk-consumer-validation.yml').read_text()
        self.assertIn('key: macos-x64, os: macos-15-intel, arch: x86_64', text)
        self.assertIn('test "$(uname -m)" = arm64', text)
        step=text.split('      - name: Install pinned Windows LLVM\n',1)[1].split('      - name:',1)[0]
        local=step.split("if ($env:RUNNER_NAME -eq 'windows-ci-02') {",1)[1].split('} else {',1)[0]
        self.assertIn('7z.exe',local)
        self.assertIn('clang version 22\\.1\\.8',local)
        self.assertNotIn('Start-Process',local)
