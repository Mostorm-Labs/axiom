# Hosted-only. Exercise the Framework ACL overload and real inert compiler, never sign or run the samples.
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or $PSVersionTable.PSVersion.Major -ne 5 -or
    $PSVersionTable.PSVersion.Minor -ne 1) { throw 'Unexpected fixture test host' }
& "$PSScriptRoot/test-fixture-sign.ps1"
. "$PSScriptRoot/fixture-python.ps1"
$phase = 'path'
$root = Join-Path $env:RUNNER_TEMP ([guid]::NewGuid().ToString('N'))
$runtime = "${root}-python"
if (Test-Path -LiteralPath $runtime) { throw 'Stale test directory' }
$env:PATH = "$env:SystemRoot\System32"
if (Get-Command python,py -ErrorAction SilentlyContinue) { throw 'Unexpected ambient Python' }
$owned = $false
try {
    Save-FixturePython $runtime ([ref]$phase)
    $phase = 'reject-corruption'
    $bad = Join-Path $runtime 'bad.zip'
    [IO.File]::WriteAllText($bad,'invalid')
    $rejected = $false
    try { Assert-FixtureArchive $bad } catch { $rejected = $_.Exception.Message -ceq 'archive' }
    if (!$rejected) { throw 'bad archive accepted' }
    foreach ($kind in 'EXE','DLL') {
        Assert-FixtureDirectory $root (!$owned) ([ref]$phase)
        $owned = $true
        $exe = New-FixturePython $runtime $kind ([ref]$phase)
        $phase = 'entry'
        # Hosted job cannot qualify. Require both entry and refusal before compiling.
        $env:AXIOM_FIXTURE = $kind
        $filter = Get-Command ForEach-Object -CommandType Cmdlet
        $lines = @(& $exe -E -s -S -B -u "$PSScriptRoot/diagnostic.py" 2>$null | & $filter { $_ })
        if ($LASTEXITCODE -ne 1 -or ($lines -join '/') -cne 'Fixture python-entry/Fixture admission failed') { throw 'entry' }
        $phase = 'compile'
        & $exe -E -s -S -B -u -c 'import sys,tempfile,pathlib,diagnostic,autosign
with tempfile.TemporaryDirectory(dir=sys.argv[1]) as d:
    p=diagnostic.fixture(pathlib.Path(d),sys.argv[2])
    autosign.check_image(p.read_bytes(),None,sys.argv[2]==sys.argv[3])' $root $kind DLL 2>$null
        if ($LASTEXITCODE) { throw 'compile' }
        Write-Host "Fixture $kind unsigned PE ok"
    }
} catch { throw "Fixture test failed at $phase" }
finally {
    try {
        if (Test-Path -LiteralPath $runtime) { Remove-Item -LiteralPath $runtime -Force -Recurse }
        if (Test-Path -LiteralPath $runtime) { throw 'remaining' }
    } catch { throw 'Runtime test cleanup failed' }
    if ($owned) {
        try { [IO.Directory]::Delete($root,$false) } catch { throw 'Fixture test cleanup failed' }
    }
}
