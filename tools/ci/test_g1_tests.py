import re
import unittest
from unittest.mock import patch
from tools.ci.g1_tests import BUDGET, light, unrelated


class HistoryTier(unittest.TestCase):
    def test_only_known_unrelated_pr(self):
        env = dict(GITHUB_EVENT_NAME='pull_request', G1_BASE='base', G1_HEAD='head', G1_COUNT='1')
        with patch('tools.ci.g1_tests.changed_paths', return_value=['demos/web/app.css']) as diff:
            self.assertTrue(light(env))
            diff.assert_called_once_with('base', 'head', 1)
            for event in ['push', 'schedule', 'workflow_dispatch', 'workflow_call']:
                self.assertFalse(light(dict(env, GITHUB_EVENT_NAME=event)))
            diff.side_effect = ValueError()
            self.assertFalse(light(env))
        for paths in [[], ['unknown'], ['docs/../escape.md'], ['runtime/semantic/source.cpp'],
                      ['docs/a.md', 'schema/x'], ['runtime/interaction/src/editor_history.cpp']]:
            self.assertFalse(unrelated(paths))

    def test_keep_other_limits_and_failures(self):
        prefix = 'fc08.section_c.Accepted/SectionHistoryBudget.ActualBidirectionalAdmission/'
        self.assertEqual([i for i in range(5) if re.search(BUDGET, prefix + str(i))], [0, 1])
        self.assertFalse(re.search(BUDGET, 'fc08.section_c_allocation.Failure'))
