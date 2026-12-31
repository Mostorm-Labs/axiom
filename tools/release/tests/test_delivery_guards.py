"""Exercise the actual credential-free workflow assertions with synthetic values."""
import os
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


def assertion(workflow, job):
    source = (ROOT / '.github/workflows' / workflow).read_text()
    section = source.split('\n  ' + job + ':\n', 1)[1]
    section = re.split(r'\n  (?=\S)', section, maxsplit=1)[0]
    script = section.split('        run: |\n', 1)[1]
    lines = []
    for line in script.splitlines():
        if line and not line.startswith('          '):
            break
        lines.append(line[10:])
    return '\n'.join(lines) + '\n'


def run_guard(workflow, job, values):
    return subprocess.run(['bash', '-c', assertion(workflow, job)],
                          env={'PATH': os.defpath, **values}, capture_output=True).returncode


class DeliveryGuards(unittest.TestCase):
    def test_build_sentinel_rejects_missing_or_unsuccessful_inputs(self):
        values = dict(IDENTITY='success', VERIFY='success', CLEANUP='success', ROUND='success',
                      READY='success', READY_PROOF='true', BUILD='251', RECIPIENT='synthetic',
                      FILES='synthetic', METADATA='synthetic')
        self.assertEqual(run_guard('sdk-execute.yml', 'auto-release-sentinel', values), 0)
        for name in ('IDENTITY', 'VERIFY', 'CLEANUP', 'ROUND', 'READY'):
            for value in ('failure', 'skipped', 'cancelled'):
                with self.subTest(name=name, value=value):
                    self.assertNotEqual(run_guard('sdk-execute.yml', 'auto-release-sentinel', values | {name:value}), 0)
        for name in ('READY_PROOF', 'BUILD', 'RECIPIENT', 'FILES', 'METADATA'):
            with self.subTest(name=name):
                self.assertNotEqual(run_guard('sdk-execute.yml', 'auto-release-sentinel', values | {name:''}), 0)

    def test_candidate_requires_matching_scope_and_verified_results(self):
        common = dict(GITHUB_RUN_ATTEMPT='1', GITHUB_REF_PROTECTED='true', GITHUB_RUN_NUMBER='251')
        full = dict(common, GITHUB_REF_NAME='v2.12.7-rc.3', ADMIT='success', SDK='success',
                    READY='true', BUILD='251', METADATA='proof', WEB='skipped')
        web = dict(common, GITHUB_REF_NAME='web-v2.12.7-rc.3', ADMIT='skipped', SDK='skipped',
                   WEB='success', VERIFIED='true')
        for values in (full, web):
            def check(**overrides):
                return run_guard('sdk-preview-release.yml','candidate-complete',values | overrides)
            self.assertEqual(check(),0)
            for field in values.keys() - {'GITHUB_REF_NAME', 'GITHUB_RUN_NUMBER'}:
                self.assertNotEqual(check(**{field:''}),0,field)
            for bad in ('failure','cancelled','skipped'):
                self.assertNotEqual(check(**{'WEB' if values is web else 'SDK':bad}),0)
        self.assertNotEqual(run_guard('sdk-preview-release.yml','candidate-complete',full | {'BUILD':'3'}),0)

    def test_final_sentinel_requires_publish_and_notify_receipts(self):
        values = dict(PUBLISHED='success', NOTIFIED='success', RELEASE_ID='17', DIGEST='synthetic')
        self.assertEqual(run_guard('release-recovery.yml', 'promoted-complete', values), 0)
        for name in ('PUBLISHED', 'NOTIFIED'):
            for value in ('failure', 'skipped', 'cancelled'):
                self.assertNotEqual(run_guard('release-recovery.yml', 'promoted-complete', values | {name:value}), 0)
        for name in ('RELEASE_ID', 'DIGEST'):
            self.assertNotEqual(run_guard('release-recovery.yml', 'promoted-complete', values | {name:''}), 0)


if __name__ == '__main__':
    unittest.main()
