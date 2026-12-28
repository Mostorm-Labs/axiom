$ErrorActionPreference = 'Stop'
# Only Axiom-specific, operator-provided configuration. Never select by discovery.
function Get-ApprovedValue($key, $configured) {
    $machine = [Environment]::GetEnvironmentVariable($key,'Machine')
    if ($configured -and $machine -and $configured -ine $machine) { return '' }
    if ($configured) { return $configured }
    return $machine
}
$env:AXIOM_UI_SID = Get-ApprovedValue 'AXIOM_UI_SID' $env:AXIOM_UI_SID
$env:WINDOWS_SIGNER_SHA256 = Get-ApprovedValue 'AXIOM_WINDOWS_SIGNER_SHA256' $env:WINDOWS_SIGNER_SHA256
if ($MyInvocation.InvocationName -eq '.') { return }
function Measure-Check($label, [scriptblock]$probe) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    try { $ok = [bool](& $probe) } catch { $ok = $false }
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
    [AxiomConsole]::Ready()
}
$sid = Measure-Check 'Approved Axiom UI SID configured' { $env:AXIOM_UI_SID -cmatch '^S-1-5-21-\d+-\d+-\d+-\d+$' }
$desktop = Measure-Check 'Dedicated Axiom desktop identity' {
    . "$PSScriptRoot/identity.ps1"
    $true
}
$pin = Measure-Check 'Approved Axiom leaf SHA256 configured' { $env:WINDOWS_SIGNER_SHA256 -match '^[0-9a-f]{64}$' }
$cert = Measure-Check 'CurrentUser matching code signing certificate with private key' {
    $hash = [Security.Cryptography.SHA256]::Create()
    $now = Get-Date
    @(Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object {
        $_.HasPrivateKey -and $_.NotBefore -le $now -and $_.NotAfter -gt $now -and
        [BitConverter]::ToString($hash.ComputeHash($_.RawData)).Replace('-', '') -ieq $env:WINDOWS_SIGNER_SHA256
    }).Count -eq 1
}
if (!$tools -or !$scheduler -or !$console -or !$sid -or !$desktop -or !$pin -or !$cert) {
    throw 'Preflight incomplete. Build, interactive tests, signing, timestamp and package checks not run.'
}
