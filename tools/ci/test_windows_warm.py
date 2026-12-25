from threading import Event
import unittest
from tools.ci.windows_warm import prepare


class Warm(unittest.TestCase):
    def test_hit_and_overlap(self):
        calls = []
        done = Event()
        def execute(*args):
            calls.append(args)
            if args[0] == 'pwsh':
                self.assertTrue(done.wait(5))
            if args[1] == 'tools/skia/fetch.py':
                done.set()
        prepare(False, execute)
        self.assertEqual(len(calls), 3)
        calls.clear()
        prepare(True, execute)
        self.assertEqual(len(calls), 2)
        self.assertFalse(any(c[0] == 'pwsh' for c in calls))

    def test_failure_propagates(self):
        for failing in ('pwsh', 'tools/skia/fetch.py', 'pip'):
            def execute(*args):
                if failing in args:
                    raise RuntimeError()
            with self.assertRaises(RuntimeError):
                prepare(False, execute)
