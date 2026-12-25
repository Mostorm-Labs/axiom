import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import unittest


HEALTH = Path(__file__).resolve().parents[2] / "windows-remote/test_rnw_health.ps1"
POWERSHELL = shutil.which("pwsh") or shutil.which("powershell")
FIXTURE = r'''
$script:sample = 0
$root = Join-Path ([IO.Path]::GetTempPath()) 'rnw-health-fixture'
function Get-Process([int]$Id) {
    $script:sample++
    $start = [DateTime]::new(2026, 1, 1)
    if ($env:AXIOM_HEALTH_SCENARIO -eq 'restarted' -and $script:sample -gt 1) {
        $start = $start.AddSeconds(1)
    }
    $process = [pscustomobject]@{
        HasExited = ($env:AXIOM_HEALTH_SCENARIO -eq 'transient' -and $script:sample -ge 3)
        Path = Join-Path $root 'AxiomRNPhysical.exe'
        SessionId = 23
        StartTime = $start
        MainWindowHandle = [IntPtr]::new(7)
        Responding = ($env:AXIOM_HEALTH_SCENARIO -ne 'transient' -or $script:sample -eq 1)
        Modules = @([pscustomobject]@{FileName = Join-Path $root 'axiom.dll'})
    }
    Add-Member -InputObject $process -MemberType ScriptMethod -Name Dispose -Value {} -PassThru
}
& $env:AXIOM_HEALTH_SCRIPT -ProcessId 11 -RuntimePath $root -SessionId 23
exit $LASTEXITCODE
'''


@unittest.skipUnless(sys.platform == "win32" and POWERSHELL, "Windows PowerShell is required")
class WindowsRemoteHealthTest(unittest.TestCase):
    def check_health(self, scenario):
        env = dict(os.environ, AXIOM_HEALTH_SCRIPT=str(HEALTH), AXIOM_HEALTH_SCENARIO=scenario)
        before = time.monotonic()
        result = subprocess.run(
            [POWERSHELL, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "RemoteSigned", "-Command", FIXTURE],
            env=env,
            capture_output=True,
            text=True,
            timeout=25,
        )
        return result, time.monotonic() - before

    def test_stable_window_requires_a_five_second_observation(self):
        result, elapsed = self.check_health("stable")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertGreaterEqual(elapsed, 5)

    def test_transient_window_is_rejected(self):
        result, _ = self.check_health("transient")
        self.assertEqual(result.returncode, 1, result.stderr)

    def test_process_replacement_is_rejected(self):
        result, _ = self.check_health("restarted")
        self.assertEqual(result.returncode, 1, result.stderr)
