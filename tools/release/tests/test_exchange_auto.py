"""Read-only automatic producer admission; no network or signing material."""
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
        for change in ({'GITHUB_JOB':'publish'}, {'GITHUB_EVENT_NAME':'pull_request'},
                       {'AXIOM_AUTO_PRODUCER':'false'}, {'GITHUB_RUN_NUMBER':'124'}):
            with self.subTest(change=change):
                self.assertFalse(self.check(self.env | change))
        for role in ('windows', 'apple', 'metadata'):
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


if __name__ == '__main__':
    unittest.main()
