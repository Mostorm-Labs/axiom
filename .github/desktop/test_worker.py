import unittest

from make_worker import render


class Launcher(unittest.TestCase):
    args = ('51019829876', 'a'*40, 'b'*32, 'c'*64, 'd'*64, 'e'*64)

    def test_pinned_no_prompt(self):
        body = render(*self.args)
        for value in self.args:
            self.assertIn(value, body)
        self.assertNotIn('pause', body.lower())
        self.assertNotIn('input(', body)
        self.assertNotIn('GITHUB_TOKEN', body)
        self.assertNotIn('__PACKET', body)
        self.assertIn('exit /b %AX_EXIT%', body)
        self.assertIn('UserInteractive', body)
        compile(body[body.rindex('# Axiom worker source'):], 'worker.py', 'exec')

    def test_no_shell_input(self):
        for i, value in enumerate(self.args):
            with self.subTest(i=i), self.assertRaises(ValueError):
                render(*self.args[:i], value[:-1]+'&', *self.args[i+1:])


if __name__ == '__main__':
    unittest.main()
