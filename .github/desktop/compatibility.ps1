# Only the fixed, reviewed RX account and public leaf are eligible as defaults.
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

function Get-RxTrusted {
    $service = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    if (!$service) { throw 'Unavailable service identity' }
    return @('S-1-5-18','S-1-5-32-544',$service)
}

# One snapshot for both decisions. Never query children after an unsafe parent.
function Get-RxAclStatus($item, $state) {
    try { $acl = Get-Acl -LiteralPath $item.FullName -ErrorAction Stop }
    catch { return 'ACL_READ_FAILED' }
    if (!$acl) { return 'ACL_UNKNOWN' }
    try {
        $trusted = Get-RxTrusted
        $principal = $acl.GetOwner([Security.Principal.SecurityIdentifier]).Value
        $rules = $acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])
        if (!$principal -or $null -eq $rules) { return 'ACL_UNKNOWN' }
        $state.ownerAllowed = $principal -in $trusted
        $state.protected = $true
        $writes = [Security.AccessControl.FileSystemRights]'Write,Delete,DeleteSubdirectoriesAndFiles,ChangePermissions,TakeOwnership'
        # Creating unrelated siblings does not allow replacing the protected directory.
        if ($item.FullName -ieq 'C:\DevTools') {
            $writes = [Security.AccessControl.FileSystemRights]'WriteAttributes,WriteExtendedAttributes,Delete,DeleteSubdirectoriesAndFiles,ChangePermissions,TakeOwnership'
        }
        foreach ($rule in $rules) {
            if (!$rule.IdentityReference.Value -or $null -eq $rule.AccessControlType -or
                $null -eq $rule.FileSystemRights -or $null -eq $rule.PropagationFlags) { return 'ACL_UNKNOWN' }
            if ($rule.AccessControlType -eq 'Allow' -and ($rule.FileSystemRights -band $writes) -and
                !($rule.PropagationFlags -band [Security.AccessControl.PropagationFlags]::InheritOnly) -and
                $rule.IdentityReference.Value -notin $trusted) { $state.protected = $false }
        }
        return 'ACL_PARSED'
    } catch { return 'ACL_PARSE_FAILED' }
}

function Test-RxPath($item) {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return $false }
    $decision = @{}
    return (Get-RxAclStatus $item $decision) -ceq 'ACL_PARSED' -and $decision.ownerAllowed -and $decision.protected
}

function Get-RxLeaf([switch]$InspectParentOnly) {
    foreach ($path in 'C:\DevTools','C:\DevTools\AutoSigning','C:\DevTools\AutoSigning\cer.cer') {
        $item = Get-Item -LiteralPath $path -Force
        if ($InspectParentOnly -and $path -eq 'C:\DevTools') {
            if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                throw 'Unsafe tools parent'
            }
            continue
        }
        if (!(Test-RxPath $item)) { throw 'Untrusted RX certificate path' }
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
