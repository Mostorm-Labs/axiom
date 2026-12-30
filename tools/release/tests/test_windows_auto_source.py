"""Synthetic CI-01 identity checks; no host, signing service or credentials."""
import json
import unittest

from tools.release import windows_source


class WindowsAutomaticSource(unittest.TestCase):
    def setUp(self):
        self.sha = 'a'*40
        self.ref = 'refs/tags/v3.1.0'
        self.env = dict(AXIOM_AUTO_WINDOWS='true', GITHUB_EVENT_NAME='push', GITHUB_REF=self.ref,
            GITHUB_SHA=self.sha, GITHUB_RUN_ID='42', GITHUB_RUN_NUMBER='17',
            GITHUB_ACTOR='alice', GITHUB_ACTOR_ID='55', GITHUB_TRIGGERING_ACTOR='alice',
            WINDOWS_RECIPIENT='age1'+'a'*58, GITHUB_REPOSITORY_ID='1306396623',
            GITHUB_REPOSITORY='Mostorm-Labs/axiom',
            GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@'+self.ref,
            GITHUB_WORKFLOW_SHA=self.sha, CONTROL_SHA='b'*40,
            CONTROL_REF='Mostorm-Labs/axiom/.github/workflows/sdk-execute.yml@refs/heads/main',
            GITHUB_JOB='build-windows', GITHUB_RUN_ATTEMPT='1', CI01_ADMITTED='42/'+self.sha,
            PARENT_RUN='42', AXIOM_BUILD_NUMBER='17', DELIVER='true', PORTABLE='true', MANUAL_RELEASE='false',
            RUNNER_NAME='windows-ci-01', RUNNER_ENVIRONMENT='self-hosted', RUNNER_OS='Windows', RUNNER_ARCH='X64',
            AXIOM_ADMISSION_PROOF=json.dumps(dict(run=42, attempt=1, sha=self.sha, ref=self.ref, build=17)))

    def test_exact_automatic_job_allows_non_tip_control_and_an_authorized_actor(self):
        self.assertTrue(windows_source.release(self.env))

    def test_later_attempt_requires_matching_proof(self):
        proof = json.loads(self.env['AXIOM_ADMISSION_PROOF']) | {'attempt':2}
        self.assertTrue(windows_source.release(self.env | {'GITHUB_RUN_ATTEMPT':'2',
                                                           'AXIOM_ADMISSION_PROOF':json.dumps(proof)}))

    def test_admitted_retry_may_have_another_maintainer(self):
        self.assertTrue(windows_source.release(self.env | {'GITHUB_TRIGGERING_ACTOR':'bob'}))

    def test_dispatch_preserves_exact_automatic_identity(self):
        self.assertTrue(windows_source.release(self.env | {'GITHUB_EVENT_NAME':'workflow_dispatch', 'MANUAL_RELEASE':'true'}))

    def test_wrong_source_runner_and_cross_round_proof_are_rejected(self):
        for key, value in (('GITHUB_EVENT_NAME','pull_request'), ('GITHUB_ACTOR_ID','0'),
                           ('GITHUB_TRIGGERING_ACTOR','bad name'), ('GITHUB_REF','refs/heads/main'),
                           ('GITHUB_JOB','publish'), ('GITHUB_RUN_ATTEMPT','2'),
                           ('CONTROL_REF','other'), ('CONTROL_SHA','bad'),
                           ('RUNNER_NAME','windows-ci-02'), ('RUNNER_ENVIRONMENT','github-hosted'),
                           ('WINDOWS_RECIPIENT','bad'), ('CI01_ADMITTED','42/other'),
                           ('AXIOM_ADMISSION_PROOF','{}'), ('AXIOM_ADMISSION_PROOF','bad')):
            with self.subTest(key=key):
                self.assertFalse(windows_source.release(self.env | {key:value}))
        proof = json.loads(self.env['AXIOM_ADMISSION_PROOF'])
        for change in ({'run':43}, {'attempt':True}, {'sha':'b'*40}, {'ref':'refs/tags/v4.0.0'}, {'build':18}):
            with self.subTest(change=change):
                self.assertFalse(windows_source.release(self.env | {'AXIOM_ADMISSION_PROOF':json.dumps(proof | change)}))


if __name__ == '__main__':
    unittest.main()
