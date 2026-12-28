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
            'EXPLORER_QUERY_FAILED','EXPLORER_ABSENT','OWNER_METHOD_FAILED','OWNER_NO_STATUS',
            'OWNER_NONZERO','OWNER_EMPTY','OWNER_MULTIPLE','OWNER_SINGLE','ACL_READ_FAILED',
            'ACL_UNKNOWN','ACL_PARSE_FAILED','ACL_PARSED','OWNER_UNTRUSTED','WRITE_UNPROTECTED'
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
    if (!('AxiomConsole' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class AxiomConsole {
    [DllImport("kernel32.dll")] static extern uint WTSGetActiveConsoleSessionId();
    [DllImport("wtsapi32.dll")] static extern bool WTSQuerySessionInformationW(IntPtr server,int id,int info,out IntPtr data,out int size);
    [DllImport("wtsapi32.dll")] static extern void WTSFreeMemory(IntPtr data);
    public static bool Ready() {
        IntPtr data; int size;
        if (WTSGetActiveConsoleSessionId()!=1 || !WTSQuerySessionInformationW(IntPtr.Zero,1,25,out data,out size)) return false;
        try {
            // WTSINFOEXW level 1, aligned union on x64, active state and UNLOCK flag.
            return size>=20 && Marshal.ReadInt32(data)==1 && Marshal.ReadInt32(data,8)==1
                   && Marshal.ReadInt32(data,12)==0 && Marshal.ReadInt32(data,16)==1;
        } finally { WTSFreeMemory(data); }
    }
}
'@
    }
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
$idle = Measure-Check 'No active RX desktop task' {
    $filter = "CommandLine LIKE '%Invoke-NearCastRxDesktopTests.ps1%'"
    @(Get-CimInstance Win32_Process -Filter $filter -Property ProcessId).Count -eq 0
}
$sidConfigured = $env:AXIOM_UI_SID
$sidMachine = [Environment]::GetEnvironmentVariable('AXIOM_UI_SID','Machine')
$sidLabel = if ($sidConfigured -or $sidMachine) { 'Explicit UI SID valid and consistent' } else { 'Fixed RX local account enabled' }
$sid = Measure-Check $sidLabel {
    $env:AXIOM_UI_SID = Resolve-AxiomSetting $sidConfigured $sidMachine { Get-RxDesktopSid }
    $env:AXIOM_UI_SID -cmatch '^S-1-5-21-\d+-\d+-\d+-\d+$'
}
$state = @{}
$owner = Measure-Check 'Single Session 1 Explorer owner' {
    Get-ExplorerStatus $state
} -successCode 'OWNER_SINGLE'
$distinct = Measure-Check 'Desktop distinct from service' {
    $state.owner -ne [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
} -enabled $owner
$matchesUser = Measure-Check 'Desktop matches selected account' {
    $state.owner -ceq $env:AXIOM_UI_SID
} -enabled ($sid -and $owner)
$ordinary = Measure-Check 'Selected account is non-admin' {
    Test-OrdinaryDesktop $env:AXIOM_UI_SID
} -enabled $sid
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
        !($state.item.Attributes -band [IO.FileAttributes]::ReparsePoint) -and
            ($state.item.PSIsContainer -eq $directory)
    } -enabled $parentsSafe
    $decision = @{}
    $readable = Measure-Check "$name ACL snapshot" { Get-RxAclStatus $state.item $decision } -enabled $exists -successCode 'ACL_PARSED'
    $trusted = Measure-Check "$name trusted owner" {
        if (!$decision.ownerAllowed) { return 'OWNER_UNTRUSTED' }
        $true
    } -enabled $readable
    $protected = Measure-Check "$name protected against replacement" {
        if (!$decision.protected) { return 'WRITE_UNPROTECTED' }
        $true
    } -enabled $readable
    $safe = $exists -and $trusted -and $protected
    if ($directory) { $parentsSafe = $safe }
    if ($entry -eq 'DevTools\AutoSigning\cer.cer') { $leafSafe = $safe }
    $source = $source -and $safe
}
$parsed = Measure-Check 'Public certificate readable and parseable' {
    $state.leaf = Get-RxLeaf
    $null -ne $state.leaf
} -enabled $leafSafe
$pin = Measure-Check 'Public leaf DER SHA256 consistent with configured pins' {
    $digest = Get-LeafDigest $state.leaf
    $machine = [Environment]::GetEnvironmentVariable('AXIOM_WINDOWS_SIGNER_SHA256','Machine')
    $env:WINDOWS_SIGNER_SHA256 = Resolve-AxiomSetting $env:WINDOWS_SIGNER_SHA256 $machine { $digest }
    $env:WINDOWS_SIGNER_SHA256 -ieq $digest
} -enabled $parsed
$dates = Measure-Check 'Public leaf within validity period' {
    $now = Get-Date
    $state.leaf.NotBefore -le $now -and $now -lt $state.leaf.NotAfter
} -enabled $parsed
$valid = Measure-Check 'Public leaf explicitly permits code signing' {
    Test-AxiomLeaf $state.leaf $env:WINDOWS_SIGNER_SHA256
} -enabled ($dates -and $pin)
Write-Host 'AutoSign DLL and EXE capability, timestamp and package verification NOT RUN during preflight.'
if (!$tools -or !$scheduler -or !$console -or !$idle -or !$tasksIdle -or !$workersIdle -or
    !$distinct -or !$matchesUser -or !$ordinary -or !$source -or !$valid) {
    throw 'Incomplete compatibility checks. No further desktop or signing operations.'
}
if ($env:GITHUB_JOB -eq 'preflight') { return }
# Bind both rounds without exporting either identifier to GitHub or future jobs.
$binding = "$env:GITHUB_RUN_ID/$env:GITHUB_SHA/$env:AXIOM_UI_SID/$env:WINDOWS_SIGNER_SHA256"
$hash = [Security.Cryptography.SHA256]::Create()
$seal = [BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::UTF8.GetBytes($binding)))
$receipt = Join-Path $env:RUNNER_TEMP "axiom-check-$env:GITHUB_RUN_ID"
if ($Recheck) {
    if ([IO.File]::ReadAllText($receipt) -cne $seal) { throw 'Rehearsal identity changed' }
} else {
    $stream = [IO.File]::Open($receipt,'CreateNew','Write','None')
    try { $bytes = [Text.Encoding]::ASCII.GetBytes($seal); $stream.Write($bytes,0,$bytes.Length) }
    finally { $stream.Dispose() }
}
