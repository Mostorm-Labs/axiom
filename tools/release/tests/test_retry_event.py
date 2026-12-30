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
