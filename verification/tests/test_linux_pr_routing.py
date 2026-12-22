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
              'const fromJSON=JSON.parse,toJSON=JSON.stringify;'
              'console.log(JSON.stringify(' + expression + '));')
    return json.loads(subprocess.check_output(['node', '-e', source,
        json.dumps([github, matrix or {'os': 'ubuntu-24.04'}, inputs or {'checkout_ref': '', 'accepted_ref': 'base'}, {}])], text=True))


class LinuxPrRoutingTest(unittest.TestCase):
    def test_all_routed_jobs_refuse_untrusted_sources(self):
        github = {'repository': 'Mostorm-Labs/axiom', 'event_name': 'pull_request',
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
                    if 'matrix.os' in expr:
                        self.assertEqual('windows-2025', evaluate(expr, github, {'os': 'windows-2025'}))
                    if 'inputs.accepted_ref' in expr:
                        self.assertNotIn('linux-amd64-ci-01', evaluate(expr, github, inputs={'accepted_ref': 'attacker'}))
                    if 'inputs.checkout_ref' in expr:
                        self.assertNotIn('linux-amd64-ci-01', evaluate(expr, github, inputs={'checkout_ref': 'attacker'}))
        self.assertGreaterEqual(count, 20)


if __name__ == '__main__':
    unittest.main()
