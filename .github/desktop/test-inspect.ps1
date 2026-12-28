$ErrorActionPreference = 'Stop'
$text = Get-Content "$PSScriptRoot/inspect-handoff.ps1" -Raw
# Load only the repository's analyzer, never the installed entry point.
. ([scriptblock]::Create($text.Substring(0,$text.IndexOf('function Read-Launcher'))))
$sample = @'
param($Arguments)
$root = 'PRIVATE_SENTINEL\NearCast\queue'
$session = Get-Process explorer.exe
Get-ScheduledTask -TaskName PRIVATE_SENTINEL
Register-ScheduledTask -TaskName PRIVATE_SENTINEL
Start-ScheduledTask -TaskName PRIVATE_SENTINEL
$packet = @{runId=$env:GITHUB_RUN_ID; revision=$env:GITHUB_SHA; digest=(Get-FileHash PRIVATE_SENTINEL)}
$packet | ConvertTo-Json | Set-Content request.json
try {
    while (!(Test-Path result.json)) { Start-Sleep 1; if ($timeout) { throw 'PRIVATE_SENTINEL' } }
    if ($reply.exitCode -ne 0) { throw 'PRIVATE_SENTINEL' }
} finally { Remove-Item request.json }
'@
$facts = @(Get-HandoffFacts $sample)
foreach ($line in $facts) {
    if ($line -cnotmatch '^STATIC [a-z_]+ L[0-9]+$' -or $line.Contains('PRIVATE')) { throw 'Unsafe output' }
}
foreach ($label in 'parameters','session','rx_hint','task_lookup','task_start','task_register',
    'revision','run_id','digest','file_write','request','reply','wait','timeout','cleanup','comparison') {
    if (!($facts -match "^STATIC $label L")) { throw "Missing $label" }
}
if ($facts -notcontains 'STATIC task_start L6') { throw 'Unexpected line' }
foreach ($invalid in 'if (PRIVATE_SENTINEL','using module PRIVATE_SENTINEL','using assembly PRIVATE_SENTINEL') {
    $failed = $false
    try { $null = Get-HandoffFacts $invalid } catch { $failed = $true }
    if (!$failed) { throw 'Invalid input accepted' }
}
$sentinel = $false
$null = Get-HandoffFacts '"$( $script:sentinel = $true )"'
if ($sentinel) { throw 'Interpolation executed' }
