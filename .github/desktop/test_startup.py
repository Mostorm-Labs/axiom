"""Inert launch tests, isolated from both the runner and signing scripts."""
import textwrap
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


HERE = Path(__file__).parent.resolve()
SHELL = shutil.which('pwsh')


class Startup(unittest.TestCase):
    def test_mode_and_cleanup(self):
        workflow = (HERE.parent/'workflows/windows-ci01.yml').read_text()
        job = workflow.split('\n  startup:\n')[1].split('\n  diagnostic:\n')[0]
        for token in ("inputs.mode == 'startup'", 'inputs.expected_sha == github.sha',
                      'github.run_attempt == 1', '*host', '*admit', '*cleanup',
                      'windows-ci-01', 'startup.ps1', 'github.actor_id'):
            self.assertIn(token, job)
        for token in ('*check', 'diagnostic.ps1', 'deploy.ps1', 'continue-on-error', 'upload-artifact'):
            self.assertNotIn(token, job)
        self.assertIn('group: axiom-ci01', workflow)
        self.assertIn('if: always() && runner.name', workflow)
        self.assertIn("if ($env:GITHUB_JOB -eq 'startup')", workflow)
        script = (HERE/'startup.ps1').read_text()
        self.assertEqual(script.count('autosign.ps1'), 1)
        self.assertIn('Parser]::ParseFile', script)
        self.assertIn("""-NoProfile -NonInteractive -File "' + $marker + '"'""", script)
        self.assertEqual((HERE/'startup-marker.ps1').read_text().strip(),
                         "[Console]::Out.WriteLine('AXIOM_ENTRY')")

    @unittest.skipUnless(SHELL, 'PowerShell needed for child process simulation')
    def test_pair_and_first_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = (HERE/'startup.ps1').read_text().split("$stage = 'scope'")[0]
            # Replace only the host binary for the local simulation.
            source = source.replace(r"Join-Path $system 'WindowsPowerShell\v1.0\powershell.exe'",
                                    '$env:TEST_SHELL')
            driver = root/'driver.ps1'
            driver.write_text(source + '\nInvoke-StartupPair $PSScriptRoot\n')
            env = dict.fromkeys(('SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','RUNNER_TEMP',
                                 'GITHUB_RUN_ID','GITHUB_JOB','GITHUB_REF','RUNNER_NAME','COMPUTERNAME'),tmp)
            env.update(TEST_SHELL=SHELL, HOME=tmp)
            marker = root/'startup-marker.ps1'
            for success in (True, False):
                marker.write_text((HERE/'startup-marker.ps1').read_text() if success else
                                  "[Console]::Error.WriteLine('PSSecurityException hidden-test'); exit 1")
                result = subprocess.run([SHELL,'-NoProfile','-File',str(driver)], env=env,
                                        capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode == 0, success, result.stdout)
                self.assertNotIn('hidden-test',result.stdout+result.stderr)
                if success:
                    self.assertLess(result.stdout.index('inherited entry=True'),
                                    result.stdout.index('minimal entry=True'))
                else:
                    self.assertIn('result=security-policy',result.stdout)
                    self.assertNotIn('Startup minimal',result.stdout)

    @unittest.skipUnless(SHELL, 'PowerShell needed for isolated cleanup')
    def test_cleanup_after_failure(self):
        workflow = (HERE.parent/'workflows/windows-ci01.yml').read_text()
        body = workflow.split('      - &cleanup')[1].split('run: |')[1].split('\n  startup:')[0]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/'sdk-7/EXE/autosign').mkdir(parents=True)
            (root/'w7').mkdir()
            (root/'sdk-8').mkdir()
            script = root/'cleanup.ps1'
            script.write_text(textwrap.dedent(body))
            subprocess.run([SHELL,'-NoProfile','-File',str(script)], check=True,
                           env=dict(HOME=tmp, GITHUB_JOB='startup', GITHUB_RUN_ID='7',
                                    GITHUB_WORKSPACE=tmp, RUNNER_TEMP=tmp), timeout=20)
            self.assertFalse((root/'sdk-7').exists())
            self.assertFalse((root/'w7').exists())
            self.assertTrue((root/'sdk-8').exists())
