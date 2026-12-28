# Hosted-only. Exercise the Framework ACL overload and real inert compiler, never sign or run the samples.
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or $PSVersionTable.PSVersion.Major -ne 5 -or
    $PSVersionTable.PSVersion.Minor -ne 1) { throw 'Unexpected fixture test host' }
. "$PSScriptRoot/fixture-directory.ps1"
$phase = 'path'
$root = Join-Path $env:RUNNER_TEMP ([guid]::NewGuid().ToString('N'))
$owned = $false
try {
    foreach ($kind in 'EXE','DLL') {
        Assert-FixtureDirectory $root (!$owned) ([ref]$phase)
        $owned = $true
        $phase = 'compile'
        python -E -s -B -u -c 'import sys,tempfile,pathlib,diagnostic,autosign
with tempfile.TemporaryDirectory(dir=sys.argv[1]) as d:
    p=diagnostic.fixture(pathlib.Path(d),sys.argv[2])
    autosign.check_image(p.read_bytes(),None,sys.argv[2]==sys.argv[3])' $root $kind DLL 2>$null
        if ($LASTEXITCODE) { throw 'compile' }
        Write-Host "Fixture $kind unsigned PE ok"
    }
} catch { throw "Fixture test failed at $phase" }
finally {
    if ($owned) {
        try { [IO.Directory]::Delete($root,$false) } catch { throw 'Fixture test cleanup failed' }
    }
}
