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

function Test-RxPath($item, $part = 'all') {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return $false }
    $acl = Get-Acl -LiteralPath $item.FullName
    $trusted = @('S-1-5-18','S-1-5-32-544',[Security.Principal.WindowsIdentity]::GetCurrent().User.Value)
    if ($part -ne 'access' -and $acl.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin $trusted) { return $false }
    if ($part -eq 'owner') { return $true }
    $writes = [Security.AccessControl.FileSystemRights]'Write,Delete,DeleteSubdirectoriesAndFiles,ChangePermissions,TakeOwnership'
    foreach ($rule in $acl.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])) {
        if ($rule.AccessControlType -eq 'Allow' -and ($rule.FileSystemRights -band $writes) -and
            !($rule.PropagationFlags -band [Security.AccessControl.PropagationFlags]::InheritOnly) -and
            $rule.IdentityReference.Value -notin $trusted) { return $false }
    }
    return $true
}

function Get-RxLeaf {
    foreach ($path in 'C:\DevTools','C:\DevTools\AutoSigning','C:\DevTools\AutoSigning\cer.cer') {
        $item = Get-Item -LiteralPath $path -Force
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
