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

    def test_final_sentinel_requires_publish_and_notify_receipts(self):
        values = dict(BUILD='success', READY='true', PUBLISH='success', NOTIFY='success',
                      RELEASE_ID='17', MANIFEST='synthetic')
        self.assertEqual(run_guard('sdk-preview-release.yml', 'release-complete', values), 0)
        for name in ('BUILD', 'PUBLISH', 'NOTIFY'):
            for value in ('failure', 'skipped', 'cancelled'):
                with self.subTest(name=name, value=value):
                    self.assertNotEqual(run_guard('sdk-preview-release.yml', 'release-complete', values | {name:value}), 0)
        for name in ('READY', 'RELEASE_ID', 'MANIFEST'):
            with self.subTest(name=name):
                self.assertNotEqual(run_guard('sdk-preview-release.yml', 'release-complete', values | {name:''}), 0)


if __name__ == '__main__':
    unittest.main()
