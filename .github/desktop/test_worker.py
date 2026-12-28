import unittest

from make_worker import render


class Launcher(unittest.TestCase):
    args = ('51019829876', 'b'*32, 'c'*64)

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
        self.assertLess(body.index('Get-FileHash'),body.index('ExtractToDirectory'))

    def test_demo_requires_positive_window_result_and_clean_build(self):
        from gate import check_demo
        request = dict(build='1.0.0.0', revision='abc')
        result = ['BUILD {"sdkVersion":"1.0.0.0","sourceRevision":"abc","dirty":false}',
                  'PASS DLL /MD external app, real HWND input, commands, isolated owners, lifecycle']
        check_demo(result, request)
        for lines in ([], result[:1], result[1:], result * 2,
                      [result[0].replace('abc','other'), result[1]]):
            with self.assertRaises(ValueError):
                check_demo(lines, request)

    def test_no_shell_input(self):
        for i, value in enumerate(self.args):
            with self.subTest(i=i), self.assertRaises(ValueError):
                render(*self.args[:i], value[:-1]+'&', *self.args[i+1:])


if __name__ == '__main__':
    unittest.main()
