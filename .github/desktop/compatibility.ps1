# Only the fixed, reviewed RX account and public leaf are eligible as defaults.
function Get-AxiomMachineDesktopSid {
    return [Environment]::GetEnvironmentVariable('AXIOM_UI_SID','Machine')
}

function Resolve-AxiomSetting([string]$configured, [string]$machine, [scriptblock]$fallback) {
    if ($configured -and $machine -and $configured -ine $machine) { throw 'Configuration conflict' }
    if ($configured) { return $configured }
    if ($machine) { return $machine }
    return (& $fallback)
}

function Get-RxDesktopSid {
    $account = Get-LocalUser -Name 'NearCastRxUi'
    if (!$account.Enabled -or $account.Name -ine 'NearCastRxUi') { throw 'RX account unavailable' }
    return $account.SID.Value
}

function Test-OrdinaryDesktop($sid) {
    $user = Get-LocalUser -SID ([Security.Principal.SecurityIdentifier]::new($sid))
    if (!$user.Enabled) { return $false }
    $admins = Get-LocalGroup -SID 'S-1-5-32-544'
    $group = [ADSI]"WinNT://$env:COMPUTERNAME/$($admins.Name),group"
    return !$group.IsMember("WinNT://$env:COMPUTERNAME/$($user.Name),user")
}

function Initialize-AxiomConsole {
    if (!('AxiomConsole' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class AxiomConsole {
    [DllImport("kernel32.dll")] static extern uint WTSGetActiveConsoleSessionId();
    [DllImport("wtsapi32.dll")] static extern bool WTSQuerySessionInformationW(IntPtr server,int id,int info,out IntPtr data,out int size);
    [DllImport("wtsapi32.dll")] static extern void WTSFreeMemory(IntPtr data);
    public static string Field(int field) {
        IntPtr data; int size;
        if (!WTSQuerySessionInformationW(IntPtr.Zero,1,field,out data,out size)) return null;
        try { return size > 2 ? Marshal.PtrToStringUni(data) : null; }
        finally { WTSFreeMemory(data); }
    }
    public static bool Ready() { return State()==1; }
    public static int State() {
        IntPtr data; int size;
        if (WTSGetActiveConsoleSessionId()!=1 || !WTSQuerySessionInformationW(IntPtr.Zero,1,25,out data,out size)) return -1;
        try {
            // WTSINFOEXW level 1, aligned union on x64, active state and UNLOCK flag.
            return size>=20 && Marshal.ReadInt32(data)==1 && Marshal.ReadInt32(data,8)==1
                   && Marshal.ReadInt32(data,12)==0 ? Marshal.ReadInt32(data,16) : -1;
        } finally { WTSFreeMemory(data); }
    }
}
'@
    }
}

# Only an explicitly locked, active console may wait. Unknown states fail closed.
function Wait-AxiomConsole {
    for ($poll = 0; $poll -le 30; $poll++) {
        $status = [AxiomConsole]::State()
        if ($status -eq 1) { return $true }
        if ($status -ne 0 -or $poll -eq 30) { return $false }
        Start-Sleep -Seconds 2
    }
}

function Resolve-SessionUser($domain,$login) {
    $account = [Security.Principal.NTAccount]::new($domain,$login)
    return $account.Translate([Security.Principal.SecurityIdentifier]).Value
}

function Get-SessionStatus($state) {
    try {
        Initialize-AxiomConsole
        if (![AxiomConsole]::Ready()) { return 'SESSION_CHANGED' }
        $domain = [AxiomConsole]::Field(7)
        $login = [AxiomConsole]::Field(5)
        if (!$domain -or !$login) { return 'SESSION_EMPTY' }
        if ($domain -ine $env:COMPUTERNAME) { return 'SESSION_NOT_LOCAL' }
        $value = Resolve-SessionUser $domain $login
        if (!$value) { return 'SESSION_EMPTY' }
        if (![AxiomConsole]::Ready() -or $domain -ine [AxiomConsole]::Field(7) -or
            $login -ine [AxiomConsole]::Field(5)) { return 'SESSION_CHANGED' }
        $state.owner = $value
        return 'SESSION_CONFIRMED'
    } catch { return 'SESSION_QUERY_FAILED' }
}

function Test-RxPath($item, [bool]$directory = $false) {
    return ($null -ne $item -and $null -ne $item.Attributes -and
        !($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -and
        $item.PSIsContainer -eq $directory -and ($directory -or $item.Length -gt 0))
}

# Detect changes within one rehearsal. Trust comes from the managed CI-01 installation.
function Get-ToolSnapshot($root) {
    if (!(Test-RxPath (Get-Item -LiteralPath $root -Force) $true)) { throw 'Invalid tool directory' }
    $hashes = foreach ($name in 'AutoSign.bat','signtool.exe','cer.cer') {
        $file = Get-Item -LiteralPath (Join-Path $root $name) -Force -ErrorAction Stop
        if (!(Test-RxPath $file)) { throw 'Invalid tool file' }
        (Get-FileHash -Algorithm SHA256 -LiteralPath $file.FullName -ErrorAction Stop).Hash
    }
    if ($hashes.Count -ne 3) { throw 'Incomplete AutoSign bundle' }
    return ($hashes -join '/')
}

function Copy-SessionTools($source, $stage, $snapshot) {
    if ((Get-ToolSnapshot $source) -cne $snapshot) { throw 'Installed tools changed' }
    foreach ($name in 'AutoSign.bat','cer.cer','signtool.exe') {
        [IO.File]::Copy((Join-Path $source $name),(Join-Path $stage $name))
    }
    if ((Get-ToolSnapshot $stage) -cne $snapshot -or (Get-ToolSnapshot $source) -cne $snapshot) {
        throw 'AutoSign copy changed'
    }
}

function Get-RxLeaf {
    foreach ($path in 'C:\DevTools','C:\DevTools\AutoSigning','C:\DevTools\AutoSigning\cer.cer') {
        $item = Get-Item -LiteralPath $path -Force
        if (!(Test-RxPath $item ($path -notlike '*.cer'))) { throw 'Unexpected RX certificate path' }
    }
    if ($item.PSIsContainer -or $item.Length -gt 65536) { throw 'Invalid public leaf' }
    $bytes = [IO.File]::ReadAllBytes($item.FullName)
    $type = [Security.Cryptography.X509Certificates.X509Certificate2]::GetCertContentType($bytes)
    if ($type -ne 'Cert') { throw 'Expected one public certificate' }
    return [Security.Cryptography.X509Certificates.X509Certificate2]::new($bytes)
}

function Get-LeafDigest($leaf) {
    $hash = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($hash.ComputeHash($leaf.RawData)).Replace('-', '') }
    finally { $hash.Dispose() }
}

function Test-AxiomLeaf($leaf, $pin) {
    $now = Get-Date
    return ($null -ne $leaf -and $leaf.NotBefore -le $now -and $now -lt $leaf.NotAfter -and
        (Get-LeafDigest $leaf) -ieq $pin -and
        @($leaf.Extensions | Where-Object { $_.Oid.Value -eq '2.5.29.37' } |
            ForEach-Object { $_.EnhancedKeyUsages } | Where-Object { $_.Value -eq '1.3.6.1.5.5.7.3.3' }).Count -eq 1)
}

# Called only before registration and after dispatch cleanup. Never stop another task.
function Test-AxiomTasksIdle($folder) {
    $tasks = $folder.GetTasks(1) # Include hidden tasks in the scheduler root.
    if ($null -eq $tasks) { return $false }
    foreach ($task in $tasks) {
        if (!$task.Name) { return $false }
        if ($task.Name -notmatch '^AxiomUI-[0-9a-f]{32}$') { continue }
        # Only disabled or ready, with no outstanding instances. Unknown is unsafe.
        if ($task.State -notin 1,3) { return $false }
        $instances = $task.GetInstances(0)
        if ($null -eq $instances -or $instances.Count -ne 0) { return $false }
    }
    return $true
}

function Test-AxiomWorkersIdle([array]$workers) {
    # Run-Axiom-SDK.cmd.in puts both payload and consumer TEMP under axui-R-R-R.
    foreach ($worker in $workers) {
        $path = $worker.ExecutablePath
        if (!$path -or $path -match '\\axui-\d+-\d+-\d+\\(payload|axiom-dll-consumer-[^\\]+)\\') {
            return $false
        }
    }
    return $true
}
