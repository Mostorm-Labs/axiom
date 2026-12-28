# Only a verified per-output failure may proceed to the second independent job step.
param([Parameter(Mandatory)][ValidateSet('EXE','DLL')][string]$Kind)
$ErrorActionPreference = 'Stop'
$stage = 'admission'
$timer = [Diagnostics.Stopwatch]::StartNew()
try {
    Write-Host "Fixture $Kind admission"
    if ($env:GITHUB_JOB -cne 'diagnostic' -or $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA" -or
        $env:EXPECTED_SHA -cne $env:GITHUB_SHA -or $env:GITHUB_REF -cne 'refs/heads/luckievan/ci01-preinstalled') { throw 'scope' }
    # The admission token belongs only to the preceding step.
    foreach ($key in 'ADMISSION_TOKEN','READ_TOKEN','GITHUB_TOKEN','GH_TOKEN','ACTIONS_RUNTIME_TOKEN','ACTIONS_ID_TOKEN_REQUEST_TOKEN') {
        [Environment]::SetEnvironmentVariable($key,$null,'Process')
    }
    $stage = 'checkout'
    $head = git rev-parse HEAD 2>$null
    if ($LASTEXITCODE -or $head -cne $env:GITHUB_SHA) { throw 'checkout' }
    Write-Host "Fixture $Kind checkout ok"
    $stage = 'path'
    $root = Join-Path $env:RUNNER_TEMP "sdk-$env:GITHUB_RUN_ID"
    . "$PSScriptRoot/fixture-python.ps1"
    Assert-FixtureDirectory $root ($Kind -ceq 'EXE') ([ref]$stage)
    $exe = New-FixturePython "$env:RUNNER_TEMP/fixture-python-$env:GITHUB_RUN_ID" $Kind ([ref]$stage)
    $stage = 'load'
    . "$PSScriptRoot/fixture-sign.ps1"
    $env:AXIOM_FIXTURE = $Kind
    $item = Join-Path $root $Kind
    $stage = 'compile'
    $clean = $false
    try {
        $digest = Invoke-FixtureFile prepare
        if ($digest -cnotmatch '^[a-f0-9]{64}$') { throw 'digest' }
        Write-Host "Fixture $Kind compiled and staged"
        $result = Invoke-FixtureSigning $item $Kind $digest ([ref]$stage)
    } finally {
        try {
            if ((Invoke-FixtureFile cleanup) -cne 'absent') { throw 'cleanup' }
            $cleanupStage = 'cleanup'
            Assert-FixtureDirectory $root $false ([ref]$cleanupStage)
            $clean = $true
            Write-Host "Fixture $Kind cleanup confirmed"
        } catch { Write-Host "Fixture $Kind cleanup failed" }
    }
    if (!$clean) { $stage = 'cleanup'; throw 'cleanup' }
    if ($result -ceq 'item-failed' -and $Kind -ceq 'EXE') {
        'result=failed' | Out-File $env:GITHUB_OUTPUT -Encoding utf8 -Append
        exit 0
    }
    if ($result -cne 'verified') { throw 'failed' }
    'result=verified' | Out-File $env:GITHUB_OUTPUT -Encoding utf8 -Append
    Write-Host "Fixture $Kind verified and removed"
} catch {
    $cause = $_.Exception.GetBaseException()
    $reason = if ($cause -is [UnauthorizedAccessException]) { 'denied' }
              elseif ($cause -is [IO.IOException]) { 'io' }
              elseif ($cause -is [Management.Automation.CommandNotFoundException]) { 'missing-command' }
              elseif ($cause -is [Management.Automation.MethodException]) { 'binding' }
              else { 'failed' }
    Write-Host "Fixture $Kind $stage $reason"
    throw 'Diagnostic stopped'
} finally {
    Write-Host "Fixture $Kind elapsed-ms $($timer.ElapsedMilliseconds)"
}
