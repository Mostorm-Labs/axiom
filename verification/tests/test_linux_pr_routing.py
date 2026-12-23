"""Linux CI remains GitHub-hosted; private-only local routes preserve platform checks."""
import json
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2] / '.github/workflows'
FILES = ('build-environment-contract.yml', 'g0-conformance.yml', 'g1-semantic-codec.yml',
         'semantic-sdk-consumer-validation.yml', 'semantic-sdk-producer-contract.yml',
         'semantic-sdk-producer.yml', 'sdk-preview-release.yml')



def evaluate(expression, github, matrix=None, inputs=None):
    source = ('const [github,matrix,inputs,vars]=JSON.parse(process.argv[1]);'
              'const fromJSON=JSON.parse,toJSON=JSON.stringify,startsWith=(a,b)=>a.startsWith(b);'
              'console.log(JSON.stringify(' + expression + '));')
    return json.loads(subprocess.check_output(['node', '-e', source,
        json.dumps([github, matrix or {'os': 'ubuntu-24.04'}, inputs or {'checkout_ref': '', 'accepted_ref': 'base'}, {}])], text=True))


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

    def test_consumer_keeps_native_intel_and_hosted_windows_llvm(self):
        text = (ROOT / 'semantic-sdk-consumer-validation.yml').read_text()
        self.assertIn('"key":"macos-x64","os":"macos-15-intel","arch":"x86_64"', text)
        self.assertIn('"key":"macos-arm64","os":"macos-15","arch":"arm64"', text)
        self.assertIn('test "$(uname -m)" = "$TARGET_ARCH"', text)
        step = text.split('      - name: Install pinned Windows LLVM\n', 1)[1].split('      - name:', 1)[0]
        self.assertIn('python tools/bootstrap_deps.py --windows-llvm', step)
        self.assertNotIn('windows-ci-02', step)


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
                if 'matrix.os' not in expr:
                    continue
                count += 1
                for os_name, key in [('ubuntu-24.04', 'linux-x86_64'), ('windows-2025', 'windows-x64-msvc-static'), ('macos-15', 'macos-arm64')]:
                    self.assertEqual(os_name, evaluate(expr, github, {'os': os_name, 'key': key}))
        self.assertGreaterEqual(count, 3)

    def test_consumer_preserves_hosted_macos_and_ios_matrix(self):
        text = (ROOT / 'semantic-sdk-consumer-validation.yml').read_text()
        native = text.split('  native:\n', 1)[1].split('  cross:\n', 1)[0]
        cross = text.split('  cross:\n', 1)[1].split('  result:\n', 1)[0]
        self.assertIn('runs-on: ${{ matrix.os }}', native)
        self.assertIn('runs-on: ${{ matrix.os }}', cross)
        for key in ('macos-arm64', 'macos-x64'):
            self.assertIn(key, native)
        self.assertIn('macos-15-intel', native)
        for key in ('ios-arm64', 'ios-simulator-arm64'):
            self.assertIn(key, cross)
        self.assertIn('include_ios', cross)
        self.assertIn('python tools/bootstrap_deps.py --windows-llvm', native)

    def test_tag_jobs_verify_main_before_checkout(self):
        text = (ROOT / 'sdk-preview-release.yml').read_text()
        block = text.split('  identity:\n', 1)[1].split('  browser-probe:\n', 1)[0]
        self.assertLess(block.index('Require a trusted main commit for publication'), block.index('uses: actions/checkout'))
        self.assertIn("main.sha !== context.sha", block)
        self.assertIn("context.ref.startsWith('refs/tags/v')", block)
        self.assertNotIn('secrets.', block)
