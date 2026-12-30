"""Synthetic CI-03 identity checks, with no Apple runner or signing access."""
import json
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

    def test_untrusted_source_host_or_round_is_rejected(self):
        for key, value in (('GITHUB_EVENT_NAME','pull_request'), ('GITHUB_ACTOR_ID','0'),
                           ('GITHUB_TRIGGERING_ACTOR','bob'), ('GITHUB_REF','refs/heads/main'),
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


if __name__ == '__main__':
    unittest.main()
