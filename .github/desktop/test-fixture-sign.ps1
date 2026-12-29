# Run only a synthetic wrapper beside an isolated copy of the orchestration functions.
$ErrorActionPreference = 'Stop'
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $testRoot
try {
    Copy-Item "$PSScriptRoot/fixture-sign.ps1" $testRoot
    . "$testRoot/fixture-sign.ps1"
    Set-Content -LiteralPath "$testRoot/autosign.ps1" -Encoding ASCII -Value @'
if ($env:AXIOM_TEST_SENTINEL -cne 'inherited' -or !(Test-Path ./private/all_files)) { exit 31 }
if ($case -eq 'batch') { exit 39 }
exit 0
'@
    function Invoke-FixtureFile($action) { return $expected }
    function Get-AuthenticodeSignature($LiteralPath) {
        if ($case -eq 'query') { throw 'mock' }
        return [pscustomobject]@{Status='Valid'; SignatureType='Authenticode'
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
        foreach ($case in 'success','batch','query','wrong','timestamp') {
            $env:WINDOWS_SIGNER_SHA256 = [BitConverter]::ToString($pin).Replace('-','')
            if ($case -eq 'wrong') { $env:WINDOWS_SIGNER_SHA256 = 'a'*64 }
            $phase = 'start'
            $before = $PWD.Path
            try { $actual = Invoke-FixtureSigning $item $kind $expected ([ref]$phase) }
            catch { $actual = $phase }
            $wanted = @{success='verified';batch='wrapper-39';query='signature-query';wrong='signer';timestamp='item-failed'}
            if ($actual -cne $wanted[$case] -or $PWD.Path -ne $before) { throw "Fixture regression $case $phase" }
        }
    }
} finally {
    Remove-Item -LiteralPath $testRoot -Recurse -Force
}
