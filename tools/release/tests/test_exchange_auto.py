"""Read-only automatic producer admission; no network or signing material."""
import os
import unittest
from unittest.mock import patch

from tools.release import exchange, trusted_run
from tools.release.tests.test_exchange import ENV, RUN, SHA, TAG


class AutomaticExchange(unittest.TestCase):
    def setUp(self):
        self.env = ENV | {'GITHUB_REF_PROTECTED':'false', 'AXIOM_AUTO_PRODUCER':'true',
                          'GITHUB_JOB':'build', 'GH_TOKEN':'synthetic-only'}
        self.event = {'source':'synthetic'}
        self.proof = {'run':int(RUN), 'attempt':1, 'sha':SHA, 'ref':TAG, 'build':123}

    def check(self, env=None, role='web', proof=None):
        with patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', return_value=self.proof if proof is None else proof) as admit, \
                patch('tools.release.github_read.GitHubRead'):
            result = exchange.automatic_producer(self.env if env is None else env, role)
            if result:
                self.assertEqual(admit.call_args.args[:2], (self.event, role))
            return result

    def test_only_admitted_same_run_web_and_protocol_producers_are_accepted(self):
        self.assertTrue(self.check())
        self.assertTrue(self.check(self.env | {'GITHUB_JOB':'protocol-candidate'}, role='protocol'))
        self.assertTrue(self.check(self.env | {'GITHUB_JOB':'build-windows'}, role='windows'))
        self.assertTrue(self.check(self.env | {'GITHUB_JOB':'native'}, role='apple'))
        for change in ({'GITHUB_JOB':'publish'}, {'GITHUB_EVENT_NAME':'pull_request'},
                       {'AXIOM_AUTO_PRODUCER':'false'}, {'GITHUB_RUN_NUMBER':'124'}):
            with self.subTest(change=change):
                self.assertFalse(self.check(self.env | change))
        for role in ('metadata',):
            self.assertFalse(self.check(role=role))
        for change in ({'run':43}, {'attempt':2}, {'attempt':True}, {'sha':'f'*40},
                       {'ref':'refs/tags/v9.9.9'}, {'build':124}):
            with self.subTest(change=change):
                self.assertFalse(self.check(proof=self.proof | change))

    def test_admission_or_api_failure_does_not_authorize(self):
        with patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', side_effect=ValueError('not admitted')), \
                patch('tools.release.github_read.GitHubRead'):
            self.assertFalse(exchange.automatic_producer(self.env, 'web'))

    def test_packet_binding_requires_live_automatic_admission(self):
        files = {'axiom-sdk-js.zip':'d'*64}
        with patch.dict(os.environ, self.env, clear=True), \
                patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', return_value=self.proof), \
                patch('tools.release.github_read.GitHubRead'), \
                patch('tools.release.candidate.contract', return_value='fixture'):
            self.assertEqual(exchange.binding('web', files)['digests'], files)
            with patch.object(trusted_run, 'admit', side_effect=ValueError('wrong job')):
                with self.assertRaises(ValueError):
                    exchange.binding('web', files)

    def test_later_attempt_binds_receipt_to_exact_attempt(self):
        env = self.env | {'GITHUB_RUN_ATTEMPT':'2'}
        proof = self.proof | {'attempt':2}
        self.assertTrue(self.check(env, proof=proof))
        self.assertFalse(self.check(env, proof=self.proof))
        with patch.dict(os.environ, env, clear=True), \
                patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', return_value=proof), \
                patch('tools.release.github_read.GitHubRead'), \
                patch('tools.release.candidate.contract', return_value='fixture'):
            self.assertEqual(exchange.binding('web', {'x.zip':'d'*64})['attempt'], 2)

    def test_admitted_tag_dispatch_uses_automatic_producer(self):
        self.assertTrue(self.check(self.env | {'GITHUB_EVENT_NAME':'workflow_dispatch'}))
        with patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', side_effect=ValueError('invalid dispatch inputs')), \
                patch('tools.release.github_read.GitHubRead'):
            self.assertFalse(exchange.automatic_producer(self.env | {'GITHUB_EVENT_NAME':'workflow_dispatch'}, 'web'))

    def test_verifier_requires_a_live_same_run_hosted_assignment(self):
        env = self.env | {'GITHUB_JOB':'verify-release', 'AXIOM_AUTO_VERIFY':'true'}
        with patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', return_value=self.proof) as admit, \
                patch('tools.release.github_read.GitHubRead'):
            self.assertTrue(exchange.automatic_verifier(env))
            self.assertEqual(admit.call_args.args[:2], (self.event, 'verify'))
            for change in ({'GITHUB_JOB':'publish'}, {'GITHUB_EVENT_NAME':'pull_request'}, {'AXIOM_AUTO_VERIFY':'false'}):
                self.assertFalse(exchange.automatic_verifier(env | change))
            with patch.object(trusted_run, 'admit', return_value=self.proof | {'attempt':2}):
                self.assertFalse(exchange.automatic_verifier(env))
            with patch.object(trusted_run, 'admit', side_effect=ValueError('foreign verifier')):
                self.assertFalse(exchange.automatic_verifier(env))

    def test_publisher_requires_its_own_live_same_run_assignment(self):
        env = self.env | {'GITHUB_JOB':'publish-auto', 'AXIOM_AUTO_PUBLISH':'true'}
        with patch.object(trusted_run, 'event_from_environment', return_value=self.event), \
                patch.object(trusted_run, 'admit', return_value=self.proof) as admit, \
                patch('tools.release.github_read.GitHubRead'):
            self.assertTrue(exchange.automatic_publisher(env))
            self.assertEqual(admit.call_args.args[:2], (self.event, 'publisher'))
            for change in ({'GITHUB_JOB':'publish'}, {'GITHUB_EVENT_NAME':'pull_request'}, {'AXIOM_AUTO_PUBLISH':'false'}):
                self.assertFalse(exchange.automatic_publisher(env | change))
            with patch.object(trusted_run, 'admit', return_value=self.proof | {'run':99}):
                self.assertFalse(exchange.automatic_publisher(env))

    def test_recovery_binding_uses_authenticated_original_not_new_run(self):
        from tools.release import recovery_admission
        identity = {'run':42, 'attempt':2, 'sha':SHA, 'ref':TAG, 'build':123}
        env = self.env | {'GITHUB_JOB':'resume', 'GITHUB_EVENT_NAME':'workflow_dispatch',
                          'AXIOM_AUTO_RECOVERY':'true', 'GITHUB_RUN_ID':'99'}
        files = {'axiom-sdk-js.zip':'d'*64}
        with patch.dict(os.environ, env, clear=True), \
                patch.object(recovery_admission, 'event_from_environment', return_value={'fixture':True}), \
                patch.object(recovery_admission, 'collect', return_value=(identity, {})), \
                patch('tools.release.github_read.GitHubRead'), \
                patch('tools.release.candidate.contract', return_value='fixture'):
            result = exchange.binding('web', files)
            self.assertEqual((result['run'], result['attempt'], result['sha']), ('42', 2, SHA))
            with patch.object(recovery_admission, 'collect', side_effect=ValueError('untrusted')):
                with self.assertRaises(ValueError): exchange.binding('web', files)


if __name__ == '__main__':
    unittest.main()
