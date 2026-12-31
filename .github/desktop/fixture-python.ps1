# Same NuGet runtime and SHA-256 as windows-tools.ps1. No shared cache, wheels or PATH changes.
. "$PSScriptRoot/fixture-directory.ps1"

function Assert-FixtureArchive([string]$Archive) {
    if ((Get-Item -LiteralPath $Archive).Attributes -band [IO.FileAttributes]::ReparsePoint -or
        (Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ine '0eb85c2dfccccf1b17352de4c397f69194035b7d37149eacc16f1147d93de3b8') {
        throw 'archive'
    }
}

function Save-FixturePython([string]$Directory, [ref]$Phase) {
    Assert-FixtureDirectory $Directory $true $Phase
    $Phase.Value = 'python-download'
    $archive = Join-Path $Directory 'py.zip'
    & "$env:SystemRoot\System32\curl.exe" -q -fsSL --proto '=https' --proto-redir '=https' --max-redirs 4 `
        --retry 4 --retry-max-time 120 --max-time 120 https://api.nuget.org/v3-flatcontainer/python/3.12.10/python.3.12.10.nupkg -o $archive *> $null
    if ($LASTEXITCODE) { throw 'download' }
    $Phase.Value = 'python-hash'
    Assert-FixtureArchive $archive
}

function New-FixturePython([string]$Directory, [ValidateSet('EXE','DLL')][string]$Kind, [ref]$Phase) {
    $Phase.Value = 'python-path'
    if (![IO.Path]::IsPathRooted($Directory) -or
        (Get-Item -LiteralPath $Directory).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'path' }
    $archive = Join-Path $Directory 'py.zip'
    $target = Join-Path $Directory $Kind
    Assert-FixtureDirectory $target $true $Phase
    $Phase.Value = 'python-hash'
    Assert-FixtureArchive $archive
    $Phase.Value = 'python-extract'
    & "$env:SystemRoot\System32\tar.exe" -xf $archive -C $target tools *> $null
    if ($LASTEXITCODE) { throw 'extract' }
    $Phase.Value = 'python-path'
    $exe = Join-Path $target 'tools\python.exe'
    foreach ($path in (Join-Path $target 'tools'),$exe) {
        if ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'path' }
    }
    $Phase.Value = 'python-version'
    & $exe -I -S -B -c 'import sys;sys.exit(sys.version_info[:3]!=(3,12,10))' *> $null
    if ($LASTEXITCODE) { throw 'version' }
    return $exe
}
