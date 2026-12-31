"""Run the automatic CI-01 admission wrapper against a fake local Python command."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
PWSH = shutil.which('pwsh')


@unittest.skipUnless(PWSH, 'PowerShell is required for the CI-01 wrapper fixture')
class AutomaticWindowsWorkflow(unittest.TestCase):
    def run_step(self, succeed, initial=False):
        text = (ROOT/'.github/workflows/sdk-execute.yml').read_text()
        marker = ('      - name: Verify CI-01 source and admission (shadow)\n' if initial else '      - &admit\n')
        body = text.split(marker, 1)[1].split('        run: |\n', 1)[1].split('\n      - ', 1)[0]
        script = '\n'.join(line[10:] for line in body.splitlines())+'\n'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root/'g42').mkdir()
            (root/'g42'/'axiom-synthetic-admission-marker').touch()
            step = root/'step.ps1'
            step.write_text(script)
            wrapper = root/'wrapper.ps1'
            wrapper.write_text(r'''
$script:calls = 0
function global:python {
    $script:calls++
    if ($env:GH_TOKEN -cne 'synthetic-token') { throw 'bad token' }
    if ($env:ADMISSION_TOKEN) { throw 'old token retained' }
    if (!(Test-Path -LiteralPath (Join-Path (Get-Location).Path 'axiom-synthetic-admission-marker') -PathType Leaf)) { throw 'bad location' }
    $global:LASTEXITCODE = if ($env:FAKE_SUCCEED -ceq 'true') { 0 } else { 1 }
}
$ok = $false
try { . $env:TEST_STEP; $ok = $true } catch {
    if ($_.Exception.Message -cin @('bad token','old token retained','bad location')) { Write-Output ('failure=' + $_.Exception.Message) }
    else { Write-Output ('failure-type=' + $_.Exception.GetType().Name) }
}
if ($script:calls -ne 1) { exit 13 }
if (Test-Path Env:GH_TOKEN) { exit 11 }
if (($env:FAKE_SUCCEED -ceq 'true') -ne $ok) { exit 12 }
''')
            output = root/'github-env'
            env = os.environ | dict(GITHUB_WORKSPACE=str(root), AXIOM_WINDOWS_RUN_ROOT=str(root), GITHUB_RUN_ID='42', GITHUB_RUN_NUMBER='17', GITHUB_RUN_ATTEMPT='1',
                GITHUB_SHA='a'*40, GITHUB_REF='refs/tags/v3.1.0', GITHUB_ENV=str(output),
                AXIOM_AUTO_WINDOWS='true', ADMISSION_TOKEN='synthetic-token', TEST_STEP=str(step),
                FAKE_SUCCEED=str(succeed).lower())
            result = subprocess.run([PWSH, '-NoProfile', '-NonInteractive', '-File', str(wrapper)],
                                    check=False, env=env, capture_output=True, text=True, timeout=15)
            self.assertEqual(result.returncode, 0, result.stdout)
            return output.read_text(encoding='utf-8-sig') if output.exists() else ''

    def test_candidate_desktop_rounds_use_control_from_product_cwd(self):
        job = (ROOT/'.github/workflows/sdk-execute.yml').read_text().split('  build-windows:\n')[1]
        self.assertIn('run: ./.github/desktop/round.ps1 unsigned -SignAfterAdmission', job)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            for checkout in ('g42', 'w42'):
                desktop = root/checkout/'.github/desktop'
                desktop.mkdir(parents=True)
                (desktop/'round.ps1').write_text(
                    "if ((Get-Location).Path -ine (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'w42')) { throw 'wrong cwd' }\n"
                    f'Write-Output "{checkout} $args"\n')
            for step, phase in [('Verify unsigned desktop', 'unsigned'),
                                ('Verify timestamped archives and signed desktop consumers', 'signed')]:
                block = job.split('      - name: '+step+'\n')[1].split('\n      - ')[0]
                self.assertIn('working-directory: ${{ steps.workroot.outputs.root }}/w${{ github.run_id }}', block)
                script = root/'step.ps1'
                script.write_text("$ErrorActionPreference = 'Stop'\n" + block.split('        run: |\n')[1])
                for tag, expected in [('v2.12.7-rc.4', 'g42'), ('v2.12.6', 'w42')]:
                    env = os.environ | dict(GITHUB_REF='refs/tags/'+tag, GITHUB_RUN_ID='42',
                                            AXIOM_WINDOWS_RUN_ROOT=str(root))
                    result = subprocess.run([PWSH, '-NoProfile', '-NonInteractive', '-File', str(script)],
                                            cwd=root/'w42', env=env, capture_output=True, text=True, timeout=15)
                    self.assertEqual(result.returncode, 0)
                    self.assertEqual(result.stdout.strip(), expected+' '+phase)

    def test_success_writes_bound_proof_and_discards_token(self):
        lines = self.run_step(True).splitlines()
        values = dict(line.lstrip('\ufeff').split('=', 1) for line in lines)
        self.assertEqual(values['CI01_ADMITTED'], '42/'+'a'*40)
        self.assertEqual(json.loads(values['AXIOM_ADMISSION_PROOF']),
                         dict(run=42, attempt=1, sha='a'*40, ref='refs/tags/v3.1.0', build=17))

    def test_failed_admission_emits_no_proof(self):
        self.assertEqual(self.run_step(False), '')

    def test_initial_step_admits_once_and_preserves_failure(self):
        self.assertIn('CI01_ADMITTED=42/', self.run_step(True, initial=True))
        self.assertEqual(self.run_step(False, initial=True), '')
        text = (ROOT/'.github/workflows/sdk-execute.yml').read_text()
        block = text.split('      - name: Verify CI-01 source and admission (shadow)\n', 1)[1]
        block = block.split('      - name: Check tools, active console', 1)[0]
        self.assertNotIn('      - &admit', block)
        self.assertNotIn('      - *admit', block)


if __name__ == '__main__':
    unittest.main()
