"""Synthetic CI-03 identity checks, with no Apple runner or signing access."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from tools.release import apple_source


class AppleAutomaticSource(unittest.TestCase):
    def setUp(self):
        self.sha = 'a'*40
        self.ref = 'refs/tags/v3.1.0'
        self.env = dict(AXIOM_AUTO_APPLE='true', GITHUB_EVENT_NAME='push', GITHUB_REF=self.ref,
            GITHUB_SHA=self.sha, GITHUB_RUN_ID='42', GITHUB_RUN_NUMBER='17', GITHUB_ACTOR='alice',
            GITHUB_ACTOR_ID='55', GITHUB_TRIGGERING_ACTOR='alice', AXIOM_RECIPIENT='age1'+'a'*58,
            GITHUB_REPOSITORY_ID='1306396623', GITHUB_REPOSITORY='Mostorm-Labs/axiom',
            GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+self.ref,
            GITHUB_WORKFLOW_SHA=self.sha, CONTROL_SHA='b'*40, AXIOM_NATIVE_TREE='c'*40,
            CONTROL_REF='Mostorm-Labs/axiom/.github/workflows/rn-execute.yml@refs/heads/main',
            GITHUB_JOB='native', GITHUB_RUN_ATTEMPT='1', AXIOM_BUILD_NUMBER='17', DELIVER='true',
            PORTABLE='true', AXIOM_RELEASE_MAC_ID='666', AXIOM_MAC_SCOPE='03',
            RUNNER_NAME='mac-ci-arm64-03-Gin', RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='macOS', RUNNER_ARCH='ARM64',
            AXIOM_ADMISSION_PROOF=json.dumps(dict(run=42, attempt=1, sha=self.sha, ref=self.ref, build=17)))

    def test_exact_automatic_job_accepts_non_tip_control(self):
        self.assertTrue(apple_source.release(self.env))

    def test_later_attempt_requires_matching_proof(self):
        proof = json.loads(self.env['AXIOM_ADMISSION_PROOF']) | {'attempt':2}
        self.assertTrue(apple_source.release(self.env | {'GITHUB_RUN_ATTEMPT':'2',
                                                         'AXIOM_ADMISSION_PROOF':json.dumps(proof)}))

    def test_admitted_retry_may_have_another_maintainer(self):
        self.assertTrue(apple_source.release(self.env | {'GITHUB_TRIGGERING_ACTOR':'bob'}))

    def test_dispatch_preserves_exact_automatic_identity(self):
        self.assertTrue(apple_source.release(self.env | {'GITHUB_EVENT_NAME':'workflow_dispatch'}))

    def test_untrusted_source_host_or_round_is_rejected(self):
        for key, value in (('GITHUB_EVENT_NAME','pull_request'), ('GITHUB_ACTOR_ID','0'),
                           ('GITHUB_TRIGGERING_ACTOR','bad name'), ('GITHUB_REF','refs/heads/main'),
                           ('GITHUB_JOB','publish'), ('GITHUB_RUN_ATTEMPT','2'), ('CONTROL_REF','other'),
                           ('CONTROL_SHA','bad'), ('AXIOM_NATIVE_TREE','bad'), ('AXIOM_RELEASE_MAC_ID','490'),
                           ('AXIOM_MAC_SCOPE','pool'), ('RUNNER_NAME','mac-ci-arm64-02'),
                           ('AXIOM_RECIPIENT','bad'), ('AXIOM_STORE_TOKEN','leaked'), ('AXIOM_ADMISSION_PROOF','{}')):
            with self.subTest(key=key):
                self.assertFalse(apple_source.release(self.env | {key:value}))
        proof = json.loads(self.env['AXIOM_ADMISSION_PROOF'])
        for change in ({'run':43}, {'attempt':True}, {'sha':'b'*40}, {'ref':'refs/tags/v4.0.0'}, {'build':18}):
            with self.subTest(change=change):
                self.assertFalse(apple_source.release(self.env | {'AXIOM_ADMISSION_PROOF':json.dumps(proof | change)}))

    def test_workflow_exports_only_the_matching_same_run_proof(self):
        root = Path(__file__).resolve().parents[3]
        workflow = (root/'.github/workflows/rn-execute.yml').read_text()
        body = workflow.split('      - name: Bind automatic Apple producer identity\n', 1)[1]
        body = body.split('        run: |\n', 1)[1].split('\n      - ', 1)[0]
        script = '\n'.join(line[10:] for line in body.splitlines())
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)/'env'
            env = os.environ | self.env | {'AXIOM_MAIN_PYTHON':sys.executable, 'GITHUB_ENV':str(output),
                                            'PROOF':self.env['AXIOM_ADMISSION_PROOF']}
            self.assertEqual(subprocess.run(['bash','-e','-c',script], env=env, capture_output=True).returncode, 0)
            self.assertEqual(json.loads(output.read_text().removeprefix('AXIOM_ADMISSION_PROOF=')),
                             json.loads(self.env['AXIOM_ADMISSION_PROOF']))
            output.unlink()
            env['PROOF'] = json.dumps(json.loads(env['PROOF']) | {'run':43})
            self.assertNotEqual(subprocess.run(['bash','-e','-c',script], env=env, capture_output=True).returncode, 0)
            self.assertFalse(output.exists())

    def test_apple_admission_reads_use_the_trusted_system_ca(self):
        root = Path(__file__).resolve().parents[3]
        workflow = (root / '.github/workflows/rn-execute.yml').read_text()

        def check(source):
            for name in ('Verify Apple source and admission (shadow)',
                         'Recheck Apple source after regression'):
                step = source.split('      - name: ' + name + '\n', 1)[1].split('\n      - ', 1)[0]
                environment = step.split('        env:\n', 1)[1].split('\n        run:', 1)[0]
                self.assertEqual(environment.count('          SSL_CERT_FILE: /etc/ssl/cert.pem\n'), 1)
                self.assertIn('tools.release.trusted_run apple', step)

        check(workflow)
        for name in ('Verify Apple source and admission (shadow)',
                     'Recheck Apple source after regression'):
            prefix, rest = workflow.split('      - name: ' + name + '\n', 1)
            for replacement in ('', '          SSL_CERT_FILE: /tmp/untrusted.pem\n'):
                with self.subTest(step=name, replacement=replacement):
                    altered = prefix + '      - name: ' + name + '\n' + rest.replace(
                        '          SSL_CERT_FILE: /etc/ssl/cert.pem\n', replacement, 1)
                    with self.assertRaises(AssertionError):
                        check(altered)


if __name__ == '__main__':
    unittest.main()
