import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.ci.check_regression import REQUIRED, check

ROOT = Path(__file__).resolve().parents[2] / ".github/workflows"


class HostedBundle(unittest.TestCase):
    def test_formal_bundle_binds_three_uploads_to_the_regression(self):
        text = (ROOT / 'pr-ios.yml').read_text()
        self.assertIn('runs-on: macos-15', text)
        self.assertIn('AXIOM_REGRESSION_SHA: ${{ inputs.regression_sha }}', text)
        self.assertIn('value: ${{ jobs.verify.outputs.evidence }}', text)
        self.assertIn('evidence: ${{ steps.requirements.outputs.evidence }}', text)
        for target in ('ios-arm64', 'ios-simulator-arm64'):
            self.assertEqual(text.count('python tools/ci/verify_native_sdk.py ' + target), 1)
            self.assertIn(f'path: out/ci-native-evidence-{target}.json', text)
        self.assertEqual(text.count('run: bash .github/routing/apple-adapter.sh'), 1)
        self.assertIn('path: verification/evidence/g0/gt-g0-13', text)
        self.assertEqual(text.count('if-no-files-found: error'), 3)
        for role in ('device', 'simulator', 'adapter'):
            self.assertIn('steps.' + role + '_upload.outputs.artifact-id', text)

        script = text.rsplit('run: |', 1)[1]
        sha = 'a' * 40
        env = dict(DEVICE='success', SIM='success', ADAPTER='success', REQUEST='true',
                   DEVICE_ID='11', SIM_ID='12', ADAPTER_ID='13', AXIOM_REGRESSION_SHA=sha,
                   GITHUB_SHA=sha, CONTROL_SHA=sha, GITHUB_REF='refs/tags/v1.2.3',
                   GITHUB_EVENT_NAME='push', GITHUB_RUN_ATTEMPT='1', GITHUB_RUN_ID='42')
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'output'
            env['GITHUB_OUTPUT'] = str(path)
            for change in ([{k: value} for k in ('DEVICE', 'SIM', 'ADAPTER')
                            for value in ('', 'failure', 'cancelled', 'skipped')] +
                           [{k: value} for k in ('DEVICE_ID', 'SIM_ID', 'ADAPTER_ID')
                            for value in ('', '0', 'other')] +
                           [dict(DEVICE_ID='13'), dict(SIM_ID='11'), dict(ADAPTER_ID='12'),
                            dict(REQUEST='false', SIM='skipped'), dict(GITHUB_RUN_ATTEMPT='2'),
                            dict(AXIOM_REGRESSION_SHA=''), dict(AXIOM_REGRESSION_SHA='b' * 40)]):
                with self.subTest(change=change):
                    self.assertNotEqual(subprocess.run(['/bin/bash', '-ec', script], env=env | change).returncode, 0)
                    self.assertFalse(path.exists())
            subprocess.run(['/bin/bash', '-ec', script], env=env, check=True)
            proof = f'42:1:{sha}:refs/tags/v1.2.3'
            self.assertEqual(path.read_text().strip(), 'evidence=' + proof)

        jobs = {k: dict(result='success') for k in REQUIRED}
        for name in ('route_mac', 'route_win'):
            jobs[name]['outputs'] = {'target': 'hosted'}
        outputs = dict(device='success', simulator='success', adapter='success', evidence=proof)
        jobs['apple']['outputs'] = outputs
        self.assertEqual(check(jobs, env), proof)
        for key in outputs:
            for value in (None, '', 'failure', 'skipped', 'cancelled', 'abandoned'):
                altered = dict(outputs)
                if value is None:
                    del altered[key]
                else:
                    altered[key] = value
                self.assertIsNone(check(jobs | {'apple': dict(result='success', outputs=altered)}, env))
        for change in [dict(GITHUB_RUN_ID='43'), dict(GITHUB_REF='refs/tags/v1.2.4'),
                       dict(GITHUB_SHA='b' * 40, CONTROL_SHA='b' * 40)]:
            self.assertIsNone(check(jobs, env | change))

    def test_exact_results(self):
        text = (ROOT / 'pr-ios.yml').read_text()
        script = text.rsplit('run: |', 1)[1]
        for requested, sim in [('true', 'success'), ('false', 'skipped')]:
            env = dict(DEVICE='success', ADAPTER='success', REQUEST=requested, SIM=sim)
            for key in env:
                for value in ('', 'failure', 'cancelled', 'skipped', 'success', env[key]):
                    result = subprocess.run(['/bin/bash', '-ec', script],
                                            env=env | {key: value, 'GITHUB_EVENT_NAME': 'pull_request'})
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
