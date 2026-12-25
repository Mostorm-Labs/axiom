import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2] / ".github/workflows"


class HostedBundle(unittest.TestCase):
    def test_exact_results(self):
        text = (ROOT / 'pr-ios.yml').read_text()
        script = text.rsplit('run: |', 1)[1]
        for requested, sim in [('true', 'success'), ('false', 'skipped')]:
            env = dict(DEVICE='success', ADAPTER='success', REQUEST=requested, SIM=sim)
            for key in env:
                for value in ('', 'failure', 'cancelled', 'skipped', 'success', env[key]):
                    result = subprocess.run(['/bin/bash', '-ec', script], env=env | {key: value})
                    self.assertEqual(result.returncode == 0, value == env[key])

    def test_no_substitution(self):
        text = (ROOT / 'pr-apple-check.yml').read_text()
        script = text.rsplit('run: |', 1)[1]
        env = dict(DARWIN='skipped', BUNDLED='true', ROLE='adapter', DECISION='skipped', NATIVE='skipped',
                   ADAPTER='skipped', OUTCOME='success')
        for key in ('DARWIN', 'DECISION', 'NATIVE', 'ADAPTER', 'OUTCOME'):
            for value in ('', 'failure', 'cancelled', 'skipped', 'success'):
                result = subprocess.run(['/bin/bash', '-ec', script], env=env | {key: value})
                self.assertEqual(result.returncode == 0, value == env[key])

    def test_darwin_required(self):
        script = (ROOT / 'pr-apple-check.yml').read_text().rsplit('run: |', 1)[1]
        env = dict(ROLE='mac_host', BUNDLED='false', NATIVE='skipped', ADAPTER='skipped',
                   DECISION='success')
        for route in ('local', 'hosted'):
            for darwin in ('success', 'failure', 'skipped', 'cancelled'):
                result = subprocess.run(['/bin/bash', '-ec', script],
                                        env=env | dict(ROUTE=route, DARWIN=darwin))
                self.assertEqual(result.returncode == 0,
                                 darwin == ('success' if route == 'hosted' else 'skipped'))
