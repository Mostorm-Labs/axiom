import unittest

from tools.release.pagination import collect


class PaginationTests(unittest.TestCase):
    def test_complete_history_across_pages(self):
        pages = {'runs?per_page=100': {'total_count': 101, 'workflow_runs': [{'id': n} for n in range(1, 101)]},
                 'runs?per_page=100&page=2': {'total_count': 101, 'workflow_runs': [{'id': 101}]}}
        self.assertEqual(len(collect(pages.__getitem__, 'runs?per_page=100', 'workflow_runs')), 101)

    def test_inconsistent_and_repeated_pages_fail_closed(self):
        first = {'total_count': 101, 'workflow_runs': [{'id': n} for n in range(1, 101)]}
        for second in ({'total_count': 102, 'workflow_runs': [{'id': 101}]},
                       {'total_count': 101, 'workflow_runs': []},
                       {'total_count': 101, 'workflow_runs': [{'id': 1}]},
                       {'total_count': 101, 'workflow_runs': [{}]}):
            pages = {'x?per_page=100': first, 'x?per_page=100&page=2': second}
            with self.subTest(second=second), self.assertRaises((ValueError, KeyError)):
                collect(pages.__getitem__, 'x?per_page=100', 'workflow_runs')
