from pathlib import Path
import re
import unittest

from tools.release import retry_event


class RetryEventTests(unittest.TestCase):
    def test_only_explicit_full_release_and_exact_sha(self):
        sha = 'a' * 40
        inputs = {'publish_release': 'true', 'reviewed_sha': sha, 'web_preview': 'off',
                  'protocol_validate': 'false', 'protocol_publish': 'false', 'browser_probe_only': 'false'}
        retry_event.validate('push', sha, None)
        retry_event.validate('workflow_dispatch', sha, inputs)
        for changes in ({'publish_release': 'false'}, {'publish_release': 1}, {'reviewed_sha': 'b' * 40},
                        {'web_preview': 'publish'}, {'protocol_publish': 'true'}, {'protocol_validate': 0},
                        {'browser_probe_only': True}, {'web_only': 'x'}, {'unknown_mode': 'true'}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                retry_event.validate('workflow_dispatch', sha, inputs | changes)
        for event, data in (('pull_request', inputs), ('workflow_dispatch', None)):
            with self.assertRaises(ValueError):
                retry_event.validate(event, sha, data)

    def test_full_dispatch_accepts_only_disabled_formal_web(self):
        sha = 'a' * 40
        inputs = {'web_formal': 'false', 'reviewed_sha': sha,
                  'protocol_validate': 'false', 'protocol_publish': 'false',
                  'web_preview': 'off', 'publish_release': 'true', 'browser_probe_only': 'false'}
        retry_event.validate('workflow_dispatch', sha, inputs)
        retry_event.validate('workflow_dispatch', sha, inputs | {
            'web_formal': False, 'publish_release': True, 'protocol_validate': False,
            'protocol_publish': False, 'browser_probe_only': False})
        retry_event.validate('workflow_dispatch', sha, {k: v for k, v in inputs.items() if k != 'web_formal'})
        for value in (True, 'true', '', None, 0, 1, '0', 'False', ' false'):
            with self.subTest(value=value), self.assertRaises(ValueError):
                retry_event.validate('workflow_dispatch', sha, inputs | {'web_formal': value})
        for change in ({'web_only': ''}, {'web_only': 'x'}, {'protocol_publish': 'true'},
                       {'web_preview': 'validate'}, {'unknown_mode': 'false'}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                retry_event.validate('workflow_dispatch', sha, inputs | change)

    def test_dispatch_schema_requires_explicit_retry_policy(self):
        workflow = (Path(__file__).resolve().parents[3] / '.github/workflows/sdk-preview-release.yml').read_text()
        inputs = workflow.split('  workflow_dispatch:\n    inputs:\n', 1)[1].split('\n  push:', 1)[0]
        self.assertEqual(set(re.findall(r'^      ([a-z_]+):$', inputs, re.M)), retry_event.ALLOWED_INPUTS)
