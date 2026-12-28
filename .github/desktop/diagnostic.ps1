# Only a verified per-output failure may proceed to the second independent job step.
param([Parameter(Mandatory)][ValidateSet('EXE','DLL')][string]$Kind)
$ErrorActionPreference = 'Stop'
$stage = 'admission'
$timer = [Diagnostics.Stopwatch]::StartNew()
try {
    Write-Host "Fixture $Kind admission"
    if ($env:GITHUB_JOB -cne 'diagnostic' -or $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA" -or
        $env:EXPECTED_SHA -cne $env:GITHUB_SHA -or $env:GITHUB_REF -cne 'refs/heads/luckievan/ci01-preinstalled') { throw 'scope' }
    $stage = 'checkout'
    $head = git rev-parse HEAD 2>$null
    if ($LASTEXITCODE -or $head -cne $env:GITHUB_SHA) { throw 'checkout' }
    Write-Host "Fixture $Kind checkout ok"
    $stage = 'path'
    $root = Join-Path $env:RUNNER_TEMP "sdk-$env:GITHUB_RUN_ID"
    . "$PSScriptRoot/fixture-python.ps1"
    Assert-FixtureDirectory $root ($Kind -ceq 'EXE') ([ref]$stage)
    $exe = New-FixturePython "$env:RUNNER_TEMP/fixture-python-$env:GITHUB_RUN_ID" $Kind ([ref]$stage)
    $stage = 'python-pipeline'
    $filter = Get-Command ForEach-Object -CommandType Cmdlet
    $stage = 'python-start'
    Write-Host "Fixture $Kind private-directory ok python-start"
    $env:AXIOM_FIXTURE = $Kind
    $state = @{entry=$false; clean=$false; failed=$false; verified=$false}
    & $exe -E -s -S -B -u "$PSScriptRoot/diagnostic.py" 2>$null | & $filter {
        $stage = 'python-pipeline'
        if ($_ -ceq 'Fixture python-entry') { $state.entry = $true }
        if ($_ -ceq 'Fixture cleanup absent') { $state.clean = $true }
        if ($_ -ceq 'Fixture single-output failed') { $state.failed = $true }
        if ($_ -ceq "AutoSign verified $Kind") { $state.verified = $true }
        if ($_ -cmatch '\AFixture (python-entry|compile start|compile ok|elapsed-ms [0-9]+|cleanup absent|(single-output|admission|compile|sign-verify|private-directory|cleanup) failed)\z' -or
            $_ -cmatch '\AAutoSign (staging inputs|inputs staged|invoking wrapper|output set ok|unchanged unsigned output|PE consistent|checking signature and timestamp|cleanup (ok|failed)|(verified|invalid result) (EXE|DLL)|(batch|DLL|EXE) (process-start-failed|script-preflight|certificate|private-stage|snapshot|tool-copy|queue|working-directory|cmd-launch|batch-nonzero|location-cleanup|signature-query|authenticode|timestamp|signer|startup-or-unclassified|batch-ok|signature-and-timestamp-ok))\z') {
            Write-Host "$Kind $_"
        }
    }
    $code = $LASTEXITCODE
    $status = if ($code -eq 0) { 'zero' } elseif ($code -eq 12) { 'item-failure' } else { 'nonzero' }
    Write-Host "Fixture $Kind python-return $status"
    if (!$state.entry) { throw 'no-entry' }
    $stage = 'cleanup-check'
    if (!$state.clean) { throw 'incomplete' }
    Assert-FixtureDirectory $root $false ([ref]$stage)
    Write-Host "Fixture $Kind cleanup confirmed"
    $stage = 'python-return'
    if ($code -eq 12 -and $state.failed -and $Kind -ceq 'EXE') {
        Write-Host 'EXE failed independently; DLL requires fresh admission'
        'result=failed' | Out-File $env:GITHUB_OUTPUT -Encoding utf8 -Append
        exit 0
    }
    if ($code -ne 0 -or !$state.verified -or $state.failed) { throw 'failed' }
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
