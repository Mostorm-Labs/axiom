param([Parameter(Mandatory)][ValidateSet('unsigned','signed')][string]$Phase,[switch]$SignAfterAdmission)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\require-runner.ps1"
if (!$SignAfterAdmission) {
    $configuredSid = $env:AXIOM_UI_SID
    $configuredPin = $env:WINDOWS_SIGNER_SHA256
    & "$PSScriptRoot/readiness.ps1" -Recheck
    . "$PSScriptRoot/identity.ps1"
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $env:EVIDENCE = (New-Item -ItemType Directory "out/b/$Phase").FullName
    $original = $env:GITHUB_OUTPUT
    $env:GITHUB_OUTPUT = "$env:EVIDENCE/packet.txt"
    try {
        & "$PSScriptRoot\share.ps1"
        $packet = Get-Content $env:GITHUB_OUTPUT -Raw | ConvertFrom-StringData
        $env:PACKET_ID = $packet.id
        $env:PACKET_SHA = $packet.sha
        $env:LAUNCHER_SHA = $packet.launcher
        $env:DISPLAY_VERSION = $packet.build
        $env:DLL_SHA = $packet.dll
        $env:ADAPTER_SHA = $packet.adapter
        & "$PSScriptRoot\dispatch.ps1"
    } finally {
        $env:GITHUB_OUTPUT = $original
        if ($env:PACKET_ID -and !$env:AXIOM_EXIT_UNCONFIRMED) {
            & "$PSScriptRoot\dispatch.ps1" -CleanupOnly
            [IO.File]::Delete("$env:EVIDENCE/owned.txt")
        }
    }
    "- $Phase desktop adapter, Demo pixel checks, installed and ZIP consumers passed ($($timer.ElapsedMilliseconds) ms)" | Out-File $env:GITHUB_STEP_SUMMARY -Encoding utf8 -Append
    if ($Phase -eq 'unsigned') { return }
    $env:AXIOM_UI_SID = $configuredSid
    $env:WINDOWS_SIGNER_SHA256 = $configuredPin
} else {
    if ($Phase -ne 'unsigned') { throw 'Invalid signing phase' }
    $packet = Get-Content 'out/b/unsigned/packet.txt' -Raw | ConvertFrom-StringData
    $env:PACKET_SHA = $packet.sha
}
$timer = [Diagnostics.Stopwatch]::StartNew()
& "$PSScriptRoot/readiness.ps1" -Recheck
if ($SignAfterAdmission) {
    . "$PSScriptRoot/product.ps1"
    Invoke-ProductPair
} else {
    python .github/desktop/finish.py signed
    if ($LASTEXITCODE) { throw 'Signed desktop verification failed' }
}
"- $Phase package and signing checks passed ($($timer.ElapsedMilliseconds) ms)" | Out-File $env:GITHUB_STEP_SUMMARY -Encoding utf8 -Append
