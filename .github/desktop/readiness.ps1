param([switch]$Recheck)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compatibility.ps1"
if ($env:COMPUTERNAME -ine 'DESKTOP-K2JOAVI' -or $env:RUNNER_NAME -cne 'windows-ci-01') {
    throw 'Unexpected rehearsal host'
}
function Measure-Check($label, [scriptblock]$probe, [bool]$enabled = $true, [string]$successCode = '') {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    if (!$enabled) {
        $line = "- $label - NOT RUN (prerequisite failed)"
        Write-Host $line
        $line | Out-File $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
        return $false
    }
    $reason = "PROBE_FAILED"
    try {
        $result = @(& $probe)
        $ok = $result.Count -eq 1 -and $result[0] -is [bool] -and $result[0]
        if ($result.Count -eq 1 -and $result[0] -is [string] -and $result[0] -cin @(
            'SESSION_QUERY_FAILED','SESSION_EMPTY','SESSION_NOT_LOCAL','SESSION_CHANGED',
            'SESSION_CONFIRMED','MARKER_PRESENT','MARKER_QUERY_FAILED'
        )) {
            $reason = $result[0]
            $ok = $reason -ceq $successCode
        } elseif ($ok) { $reason = 'OK' }
    } catch { $ok = $false }
    $status = if ($ok) { 'PASS' } else { 'MISSING or unavailable' }
    $line = "- $label - $status [$reason] ($($timer.ElapsedMilliseconds) ms)"
    Write-Output $line | Out-Host
    $line | Out-File $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
    return $ok
}
$tools = Measure-Check 'MSVC 14.51 x64' {
    $vs = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    @(& $vs -products '*' -prerelease -find 'VC\Tools\MSVC\14.51.*\bin\Hostx64\x64\cl.exe').Count -gt 0
}
$scheduler = Measure-Check 'Task Scheduler service' { (Get-Service Schedule).Status -eq 'Running' }
$console = Measure-Check 'Session 1 active and unlocked' {
    Initialize-AxiomConsole
    # Initial main admission only. All identity, idle and packet checks follow.
    if ($env:GITHUB_JOB -cin 'rehearse','build-windows' -and !$Recheck) { return Wait-AxiomConsole }
    [AxiomConsole]::Ready()
}
$tasksIdle = Measure-Check 'Axiom scheduled tasks idle and readable' {
    $schedulerApi = New-Object -ComObject 'Schedule.Service'
    $schedulerApi.Connect()
    Test-AxiomTasksIdle ($schedulerApi.GetFolder('\'))
}
$workersIdle = Measure-Check 'No residual Session 1 Axiom workers and paths readable' {
    $names = 'python.exe','ctest.exe','axiom_windows_public_adapter_tests.exe','axiom_example.exe',
             'axiom_c_loader.exe','axiom_bridge_tests.exe','axiom_nearhub_consumer.exe'
    $filter = "SessionId = 1 AND (" + (($names | ForEach-Object { "Name = '$_'" }) -join ' OR ') + ')'
    $workers = @(Get-CimInstance Win32_Process -Filter $filter -Property ExecutablePath -ErrorAction Stop)
    Test-AxiomWorkersIdle $workers
}
$idle = Measure-Check 'Desktop command marker absent' {
    $filter = "CommandLine LIKE '%Invoke-NearCastRxDesktopTests.ps1%'"
    try {
        if (@(Get-CimInstance Win32_Process -Filter $filter -Property ProcessId -ErrorAction Stop).Count) {
            return 'MARKER_PRESENT'
        }
        return $true
    } catch { return 'MARKER_QUERY_FAILED' }
}
$state = @{}
if ($env:GITHUB_JOB -ceq 'build-windows') {
    $distinct = $matchesUser = $ordinary = $true
} else {
    $sidConfigured = $env:AXIOM_UI_SID
    $sidMachine = [Environment]::GetEnvironmentVariable('AXIOM_UI_SID','Machine')
    $sidLabel = if ($sidConfigured -or $sidMachine) { 'Explicit UI SID valid and consistent' } else { 'Fixed RX local account enabled' }
    $sid = Measure-Check $sidLabel {
        $env:AXIOM_UI_SID = Resolve-AxiomSetting $sidConfigured $sidMachine { Get-RxDesktopSid }
        $env:AXIOM_UI_SID -cmatch '^S-1-5-21-\d+-\d+-\d+-\d+$'
    }
    $state = @{}
    $owner = Measure-Check 'Active local Session 1 identity' {
        Get-SessionStatus $state
    } -successCode 'SESSION_CONFIRMED'
    $distinct = Measure-Check 'Desktop distinct from service' {
        $state.owner -ne [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    } -enabled $owner
    $matchesUser = Measure-Check 'Desktop matches selected account' {
        $state.owner -ceq $env:AXIOM_UI_SID
    } -enabled ($sid -and $owner)
    $ordinary = Measure-Check 'Selected account is non-admin' {
        Test-OrdinaryDesktop $env:AXIOM_UI_SID
    } -enabled $sid
}
$source = $true
$parentsSafe = $true
$labels = 'Tools parent','Signing directory','Public leaf','Signing wrapper','Signing executable'
$index = 0
foreach ($entry in 'DevTools','DevTools\AutoSigning','DevTools\AutoSigning\cer.cer',
                   'DevTools\AutoSigning\AutoSign.bat','DevTools\AutoSigning\signtool.exe') {
    $name = $labels[$index++]
    $directory = $entry -notmatch '\.'
    $exists = Measure-Check "$name present without redirection" {
        $state.item = Get-Item -LiteralPath "C:\$entry" -Force
        Test-RxPath $state.item $directory
    } -enabled $parentsSafe
    $safe = $exists
    if ($directory) { $parentsSafe = $exists }
    if ($entry -eq 'DevTools\AutoSigning\cer.cer') { $leafSafe = $safe }
    if ($entry -eq 'DevTools\AutoSigning') { $directorySafe = $safe }
    $source = $source -and $safe
}
$parsed = Measure-Check 'Public certificate readable and parseable' {
    $state.leaf = Get-RxLeaf
    $null -ne $state.leaf
} -enabled ($directorySafe -and $leafSafe)
# This digest is per-run evidence, computed from the managed CI-01 certificate.
# Never accept a caller- or machine-provided signer fingerprint as input.
$pin = Measure-Check 'Public leaf digest computed from managed certificate' {
    $env:AXIOM_RUN_SIGNER_DIGEST = Get-LeafDigest $state.leaf
    $env:AXIOM_RUN_SIGNER_DIGEST -cmatch '^[A-F0-9]{64}$'
} -enabled $parsed
$dates = Measure-Check 'Public leaf within validity period' {
    $now = Get-Date
    $state.leaf.NotBefore -le $now -and $now -lt $state.leaf.NotAfter
} -enabled $parsed
$valid = Measure-Check 'Public leaf explicitly permits code signing' {
    Test-AxiomLeaf $state.leaf $env:AXIOM_RUN_SIGNER_DIGEST
} -enabled ($dates -and $pin)
Write-Host 'AutoSign DLL and EXE capability, timestamp and package verification NOT RUN during preflight.'
if (!$tools -or !$scheduler -or !$console -or !$idle -or !$tasksIdle -or !$workersIdle -or
    !$distinct -or !$matchesUser -or !$ordinary -or !$source -or !$valid) {
    throw 'Incomplete compatibility checks. No further desktop or signing operations.'
}
if ($env:GITHUB_JOB -eq 'preflight') { return }
if ($env:GITHUB_JOB -ceq 'build-windows') {
    . "$PSScriptRoot/identity.ps1"
    $selectedSid = $ui.Value
} else {
    . "$PSScriptRoot/endpoint.ps1"
    $api = New-Object -ComObject 'Schedule.Service'
    $api.Connect()
    $null = Get-DesktopEndpoint ($api.GetFolder('\')) $env:AXIOM_UI_SID
    $selectedSid = $env:AXIOM_UI_SID
}
Write-Host 'Axiom preinstalled desktop endpoint ready'
$snapshot = Get-ToolSnapshot 'C:\DevTools\AutoSigning'
# Bind both rounds without exporting either identifier to GitHub or future jobs.
$binding = "$env:GITHUB_RUN_ID/$env:GITHUB_SHA/$selectedSid/$env:AXIOM_RUN_SIGNER_DIGEST/$snapshot"
$hash = [Security.Cryptography.SHA256]::Create()
$seal = [BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::UTF8.GetBytes($binding)))
$seal += "`n$snapshot"
$receipt = Join-Path $(if ($env:GITHUB_JOB -ceq 'build-windows') { $env:AXIOM_WINDOWS_RUN_ROOT } else { $env:RUNNER_TEMP }) "axiom-check-$env:GITHUB_RUN_ID"
if ($Recheck) {
    if ([IO.File]::ReadAllText($receipt) -cne $seal) { throw 'Rehearsal identity changed' }
} else {
    $stream = [IO.File]::Open($receipt,'CreateNew','Write','None')
    try { $bytes = [Text.Encoding]::ASCII.GetBytes($seal); $stream.Write($bytes,0,$bytes.Length) }
    finally { $stream.Dispose() }
}
