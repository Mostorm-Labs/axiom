"""Run, revision and path binding for the isolated Windows workspace."""
import hashlib
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from tools.release.windows_work_root import directory


class WindowsWorkRoot(unittest.TestCase):
    def setUp(self):
        self.tmp = TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name).resolve()
        self.env = dict(RUNNER_NAME='windows-ci-01', GITHUB_JOB='build-windows',
                        GITHUB_RUN_ID='42', GITHUB_RUN_ATTEMPT='1', GITHUB_SHA='a'*40,
                        ProgramData=str(self.base))
        binding = '1306396623/42/1/' + 'a'*40
        self.root = self.base / ('AxiomUI-' + hashlib.sha256(binding.encode()).hexdigest()[:32])
        self.root.mkdir()
        self.env['AXIOM_WINDOWS_RUN_ROOT'] = str(self.root)

    def test_accepts_only_current_run_attempt_and_revision(self):
        self.assertEqual(directory(self.env), self.root)
        for key, value in [('GITHUB_RUN_ID','43'),('GITHUB_RUN_ATTEMPT','2'),('GITHUB_SHA','b'*40),
                           ('RUNNER_NAME','other'),('GITHUB_JOB','other'),('ProgramData',str(self.base/'other')),
                           ('AXIOM_WINDOWS_RUN_ROOT',str(self.base/'other'))]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                directory(self.env | {key:value})

    def test_missing_and_redirected_roots_are_rejected(self):
        self.root.rmdir()
        with self.assertRaises(ValueError):
            directory(self.env)
        target = self.base/'target'
        target.mkdir()
        try:
            self.root.symlink_to(target, target_is_directory=True)
        except OSError:
            self.skipTest('directory symlink unavailable')
        with self.assertRaises(ValueError):
            directory(self.env)


if __name__ == '__main__':
    unittest.main()
