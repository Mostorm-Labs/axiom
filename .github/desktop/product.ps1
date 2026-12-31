$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/fixture-directory.ps1"
. "$PSScriptRoot/fixture-sign.ps1"

function Invoke-ProductCheck($Action) {
    $lines = @(& "$env:ROOT\v\Scripts\python.exe" -E -s -B "$PSScriptRoot/finish.py" unsigned $Action 2>$null)
    if ($LASTEXITCODE -or !$lines.Count) { throw 'product check' }
    return $lines[-1]
}

function Remove-ProductStage($Path) {
    & "$env:ROOT\v\Scripts\python.exe" -I -B -c 'import shutil,sys;shutil.rmtree(sys.argv[1])' $Path *> $null
    if ($LASTEXITCODE) { throw 'cleanup' }
}

function Invoke-ProductPair {
    $stage = 'scope'
    $owned = $false
    $clean = $false
    try {
        $base = if ($env:GITHUB_JOB -ceq 'build-windows') { $env:AXIOM_WINDOWS_RUN_ROOT } else { $env:RUNNER_TEMP }
        if ($env:GITHUB_JOB -cnotin 'rehearse','build-windows' -or $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA" -or
            $env:ROOT -ine (Join-Path $base "sdk-$env:GITHUB_RUN_ID")) { throw 'scope' }
        foreach ($key in 'ADMISSION_TOKEN','READ_TOKEN','GITHUB_TOKEN','GH_TOKEN','ACTIONS_RUNTIME_TOKEN','ACTIONS_ID_TOKEN_REQUEST_TOKEN') {
            [Environment]::SetEnvironmentVariable($key,$null,'Process')
        }
        $root = Join-Path $env:ROOT 'product'
        Assert-FixtureDirectory $root $true ([ref]$stage)
        $owned = $true
        $stage = 'desktop-binding'
        $inputs = (Invoke-ProductCheck prepare).Split(' ')
        if ($inputs.Count -ne 2 -or $inputs[0] -cnotmatch '^[a-f0-9]{64}$' -or $inputs[1] -cnotmatch '^[a-f0-9]{64}$') { throw 'input' }
        $verified = @{}
        $index = 0
        foreach ($kind in 'EXE','DLL') {
            $stage = 'readiness'
            & "$PSScriptRoot/readiness.ps1" -Recheck
            $receipt = $null
            $result = Invoke-FixtureSigning (Join-Path $root $kind) $kind $inputs[$index++] ([ref]$stage) ([ref]$receipt)
            if ($result -cne 'verified' -or $receipt -cnotmatch '^[a-f0-9]{64}$') { throw 'verification' }
            $verified[$kind] = $receipt
        }
        $stage = 'writeback-package'
        $env:VERIFIED_EXE = $verified.EXE
        $env:VERIFIED_DLL = $verified.DLL
        if ((Invoke-ProductCheck commit) -cne 'committed') { throw 'package' }
        Write-Host 'Product signed payloads repackaged and verified'
    } catch {
        Write-Host "Product $stage failed"
        throw 'Product signing stopped'
    } finally {
        Remove-Item Env:VERIFIED_EXE,Env:VERIFIED_DLL -ErrorAction SilentlyContinue
        if ($owned) {
            try {
                Remove-ProductStage $root
                $clean = !(Test-Path -LiteralPath $root)
            } catch { $clean = $false }
            Write-Host "Product signing cleanup confirmed=$clean"
        }
    }
    if (!$clean) { throw 'Signing cleanup failed' }
}
