# Only service-written records in this fresh rehearsal checkout.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/require-runner.ps1"
if ($env:GITHUB_JOB -cnotin 'rehearse','build-windows' -or $env:RUNNER_NAME -cne 'windows-ci-01') { throw 'Wrong scope' }
. "$PSScriptRoot/endpoint.ps1"
foreach ($phase in 'unsigned','signed') {
    $dir = Join-Path $PWD "out/b/$phase"
    $record = Join-Path $dir 'owned.txt'
    if (!(Test-Path -LiteralPath $record)) { continue }
    Assert-EndpointPath $dir $true
    Assert-EndpointPath $record $false
    if ([IO.File]::ReadAllText($record) -cnotmatch "\A$env:GITHUB_RUN_ID/$env:GITHUB_SHA/([0-9a-f]{32})\z") {
        throw 'Foreign handoff'
    }
    $env:PACKET_ID = $Matches[1]
    $scheduler = New-Object -ComObject Schedule.Service
    $scheduler.Connect()
    $folder = $scheduler.GetFolder('\')
    Stop-RecordedInstance $folder $dir
    & "$PSScriptRoot/dispatch.ps1" -CleanupOnly
    [IO.File]::Delete($record)
}
