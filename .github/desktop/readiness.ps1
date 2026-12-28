param([switch]$Recheck)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compatibility.ps1"
if ($env:COMPUTERNAME -ine 'DESKTOP-K2JOAVI' -or $env:RUNNER_NAME -cne 'windows-ci-01') {
    throw 'Unexpected rehearsal host'
}
function Measure-Check($label, [scriptblock]$probe) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    try {
        $result = @(& $probe)
        $ok = $result.Count -eq 1 -and $result[0] -is [bool] -and $result[0]
    } catch { $ok = $false }
    $status = if ($ok) { 'PASS' } else { 'MISSING or unavailable' }
    $line = "- $label - $status ($($timer.ElapsedMilliseconds) ms)"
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
$desktop = Measure-Check 'Session 1 matches approved non-admin desktop distinct from service' {
    if (!$sid) { return $false }
    . "$PSScriptRoot/identity.ps1"
    Test-OrdinaryDesktop $ui.Value
}
$pinConfigured = $env:WINDOWS_SIGNER_SHA256
$pinMachine = [Environment]::GetEnvironmentVariable('AXIOM_WINDOWS_SIGNER_SHA256','Machine')
$pinLabel = if ($pinConfigured -or $pinMachine) { 'Explicit signer pin valid and consistent' } else { 'Fixed RX public leaf readable with trusted owner and ACL' }
$pin = Measure-Check $pinLabel {
    $env:WINDOWS_SIGNER_SHA256 = Resolve-AxiomSetting $pinConfigured $pinMachine { Get-LeafDigest (Get-RxLeaf) }
    $env:WINDOWS_SIGNER_SHA256 -match '^[0-9a-f]{64}$'
}
$store = @{}
$match = Measure-Check 'Exactly one CurrentUser My leaf matches DER SHA256' {
    if (!$pin) { return $false }
    $found = @(Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object {
        (Get-LeafDigest $_) -ieq $env:WINDOWS_SIGNER_SHA256
    })
    if ($found.Count -ne 1) { return $false }
    $store.leaf = $found[0]
    $true
}
$valid = Measure-Check 'Matching certificate in validity period with code signing EKU' {
    $match -and (Test-AxiomLeaf $store.leaf $env:WINDOWS_SIGNER_SHA256)
}
$available = Measure-Check 'Matching service certificate reports private key association' {
    $match -and $store.leaf.HasPrivateKey
}
if (!$tools -or !$scheduler -or !$console -or !$idle -or !$tasksIdle -or !$workersIdle -or !$desktop -or !$valid -or !$available) {
    throw 'Incomplete compatibility checks. No further desktop or signing operations.'
}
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
