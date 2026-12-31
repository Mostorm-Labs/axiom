"""Run, revision and path binding for the isolated Windows workspace."""
import hashlib
import json
import os
import runpy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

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

    def test_locked_inputs_and_wheels_use_the_same_private_root(self):
        from tools.release import stage_locked_assets as assets
        repo = Path(__file__).resolve().parents[3]
        sem = json.loads((repo / 'semantic-sdk.lock.json').read_text())
        fixture = self.base / 'index.json'
        entry = {'asset':'synthetic', 'sha256':'a'*64}
        fixture.write_text(json.dumps({'releaseSetId':sem['releaseSetId'],
            'hostTools':{'windows-x64':entry}, 'runtimes':{'windows-x64-msvc-static':entry}}))
        env = self.env | {'RUNNER_TEMP':str(self.base/'shared-temp'), 'GITHUB_ENV':str(self.base/'github-env')}
        with patch.dict(os.environ, env, clear=True), patch.object(assets.sys, 'platform', 'win32'), \
                patch.object(assets, 'stage_one', return_value=fixture) as staged:
            assets.stage('windows-x64-msvc-static', None)
            for call in staged.call_args_list:
                self.assertTrue(call.args[0].is_relative_to(self.root))
            self.assertIn(str(self.root / 'mirror-42'), (self.base/'github-env').read_text())
            wheels = runpy.run_path(str(repo / '.github/routing/locked-wheels.py'))
            self.assertEqual(wheels['cache_directory']('windows'), self.root/'axiom-windows-wheels')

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
