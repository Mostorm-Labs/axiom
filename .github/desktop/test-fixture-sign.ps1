# Run only a synthetic wrapper beside an isolated copy of the orchestration functions.
$ErrorActionPreference = 'Stop'
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $testRoot
try {
    Copy-Item "$PSScriptRoot/fixture-sign.ps1" $testRoot
    . "$testRoot/fixture-sign.ps1"
    Set-Content -LiteralPath "$testRoot/autosign.ps1" -Encoding ASCII -Value @'
if ($env:AXIOM_TEST_SENTINEL -cne 'inherited' -or !(Test-Path ./private/all_files)) { exit 31 }
if ($case -eq 'batch' -or ($case -eq 'second' -and $Kind -eq 'DLL')) { exit 39 }
exit 0
'@
    function Invoke-FixtureFile($action) { return $expected }
    function Get-AuthenticodeSignature($LiteralPath) {
        if ($case -eq 'query') { throw 'mock' }
        return [pscustomobject]@{Status=$(if ($case -eq 'invalid') {'UnknownError'} else {'Valid'}); SignatureType=$(if ($case -eq 'type') {'Catalog'} else {'Authenticode'})
            SignerCertificate=[pscustomobject]@{RawData=[byte[]](1,2,3)}
            TimeStamperCertificate=($case -notin 'wrong','timestamp')}
    }
    $env:AXIOM_TEST_SENTINEL = 'inherited'
    $pin = [Security.Cryptography.SHA256]::Create().ComputeHash([byte[]](1,2,3))
    foreach ($kind in 'EXE','DLL') {
        $item = Join-Path $testRoot $kind
        $name = if ($kind -eq 'EXE') { 'axiom_example.exe' } else { 'axiom.dll' }
        $null = New-Item -ItemType Directory -Path "$item/autosign/private/all_files" -Force
        Set-Content -LiteralPath "$item/autosign/$name" -Value 'inert text'
        Copy-Item "$item/autosign/$name" "$item/autosign/private/all_files"
        $expected = (Get-FileHash -LiteralPath "$item/autosign/$name").Hash.ToLowerInvariant()
        foreach ($case in 'success','batch','query','invalid','type','wrong','timestamp') {
            $env:AXIOM_RUN_SIGNER_DIGEST = [BitConverter]::ToString($pin).Replace('-','')
            if ($case -eq 'wrong') { $env:AXIOM_RUN_SIGNER_DIGEST = 'a'*64 }
            $phase = 'start'
            $before = $PWD.Path
            try { $actual = Invoke-FixtureSigning $item $kind $expected ([ref]$phase) }
            catch { $actual = $phase }
            $wanted = @{success='verified';batch='wrapper-39';query='signature-query';invalid='authenticode';type='authenticode';wrong='signer';timestamp='item-failed'}
            if ($actual -cne $wanted[$case] -or $PWD.Path -ne $before) { throw "Fixture regression $case $phase" }
        }
    }
    # Inert copies only. Exercise the product transaction through the same direct wrapper.
    Copy-Item "$PSScriptRoot/product.ps1","$PSScriptRoot/fixture-directory.ps1" $testRoot
    Set-Content "$testRoot/readiness.ps1" -Value 'param([switch]$Recheck); if (!$Recheck) { throw "mock" }'
    . "$testRoot/product.ps1"
    function Assert-FixtureDirectory($path,$create,$phase) {
        $null = New-Item -ItemType Directory -Path $path
        Copy-Item "$testRoot/EXE","$testRoot/DLL" $path -Recurse
    }
    function Remove-ProductStage($path) {
        Remove-Item -LiteralPath $path -Recurse -Force
        if ($case -eq 'cleanup') { throw 'mock' }
    }
    function Invoke-ProductCheck($action) {
        $calls.Add($action)
        if ($action -eq 'prepare') { return "$expected $expected" }
        if ($action -eq 'commit') {
            if ($env:VERIFIED_EXE -cne $expected -or $env:VERIFIED_DLL -cne $expected) { throw 'mock' }
            return 'committed'
        }
        return $expected
    }
    $saved = @{}
    $settings = @{GITHUB_JOB='rehearse';GITHUB_RUN_ID='7';GITHUB_SHA='fake';CI01_ADMITTED='7/fake'
                  ROOT=(Join-Path $testRoot 'sdk-7');RUNNER_TEMP=$testRoot;AXIOM_WINDOWS_RUN_ROOT=(Join-Path $testRoot 'private-root')}
    try {
        foreach ($key in $settings.Keys) {
            $saved[$key] = [Environment]::GetEnvironmentVariable($key)
            [Environment]::SetEnvironmentVariable($key,$settings[$key])
        }
        $null = New-Item -ItemType Directory -Path (Join-Path $testRoot 'private-root/sdk-7') -Force
        foreach ($case in 'success','release','second','timestamp','cleanup','scope') {
            $env:ROOT = if ($case -eq 'success') { Join-Path $testRoot 'sdk-7' } else { Join-Path $testRoot 'private-root/sdk-7' }
            $env:AXIOM_WINDOWS_RUN_ROOT = if ($case -eq 'scope') { Join-Path $testRoot 'wrong-root' } else { Join-Path $testRoot 'private-root' }
            $env:GITHUB_JOB = if ($case -eq 'success') { 'rehearse' } else { 'build-windows' }
            $calls = [Collections.Generic.List[string]]::new()
            $failed = $false
            try { Invoke-ProductPair }
            catch { $failed = $true }
            $wanted = switch ($case) {
                scope { '' }
                second { 'prepare EXE' }
                timestamp { 'prepare EXE' }
                default { 'prepare EXE DLL commit' }
            }
            if ($failed -ne ($case -notin 'success','release') -or ($calls -join ' ') -cne $wanted -or
                (Test-Path "$env:ROOT/product")) { throw "Product regression $case" }
        }
    } finally {
        foreach ($key in $saved.Keys) { [Environment]::SetEnvironmentVariable($key,$saved[$key]) }
    }
} finally {
    Remove-Item -LiteralPath $testRoot -Recurse -Force
}
