$ErrorActionPreference = 'Stop'
if ($env:GITHUB_JOB -ceq 'build-windows') {
    $p = $env:AXIOM_PRIVATE_DIRECTORY
    if ($env:RUNNER_NAME -cne 'windows-ci-01' -or $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$' -or
        $env:GITHUB_RUN_ATTEMPT -cnotmatch '^[1-9][0-9]*$' -or !$env:ProgramData -or !$p -or
        $env:GITHUB_SHA -cnotmatch '^[0-9a-f]{40}$') { exit 1 }
    $binding = "1306396623/$($env:GITHUB_RUN_ID)/$($env:GITHUB_RUN_ATTEMPT)/$($env:GITHUB_SHA)"
    $hash = [Security.Cryptography.SHA256]::Create()
    try { $id = ([BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::ASCII.GetBytes($binding)))).Replace('-','').Substring(0,32).ToLowerInvariant() }
    finally { $hash.Dispose() }
    $root = Join-Path $env:ProgramData "AxiomUI-$id"
    if ($env:AXIOM_WINDOWS_RUN_ROOT -ine $root -or [IO.Path]::GetDirectoryName($p) -ine $root -or
        [IO.Path]::GetFileName($p) -cnotin @("sdk-$($env:GITHUB_RUN_ID)","axiom-delivery-$($env:GITHUB_RUN_ID)","sealed-$($env:GITHUB_RUN_ID)")) { exit 1 }
    $parent = Get-Item -LiteralPath $root -Force
    if (!$parent.PSIsContainer -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
    if (!(Test-Path -LiteralPath $p)) { [IO.Directory]::CreateDirectory($p) | Out-Null }
    $item = Get-Item -LiteralPath $p -Force
    if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
    exit 0
}
$p = $env:AXIOM_PRIVATE_DIRECTORY
if (!$p -or ![IO.Path]::IsPathRooted($p) -or $p -match '(^|[\\/])\.\.([\\/]|$)') { exit 1 }
$parent = [IO.DirectoryInfo]::new([IO.Path]::GetDirectoryName($p))
if (!$parent.Exists -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
$current = [Security.Principal.WindowsIdentity]::GetCurrent().User
$trusted = @($current.Value, 'S-1-5-18', 'S-1-5-32-544')
$parentAcl = [IO.Directory]::GetAccessControl($parent.FullName)
$owner = ([Security.Principal.NTAccount]$parentAcl.Owner).Translate([Security.Principal.SecurityIdentifier]).Value
if ($owner -ne $current.Value) { exit 1 }
$write = [Security.AccessControl.FileSystemRights]::Write -bor
         [Security.AccessControl.FileSystemRights]::Delete -bor
         [Security.AccessControl.FileSystemRights]::DeleteSubdirectoriesAndFiles -bor
         [Security.AccessControl.FileSystemRights]::ChangePermissions -bor
         [Security.AccessControl.FileSystemRights]::TakeOwnership
foreach ($rule in $parentAcl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
    if ($rule.AccessControlType -eq 'Allow' -and ($rule.FileSystemRights -band $write) -and
        $rule.IdentityReference.Value -notin $trusted) { exit 1 }
}
if (![IO.Directory]::Exists($p) -and ![IO.File]::Exists($p)) {
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetOwner($current)
    $acl.SetAccessRuleProtection($true, $false)
    foreach ($sid in $trusted) {
        $who = [Security.Principal.SecurityIdentifier]::new($sid)
        $rule = [Security.AccessControl.FileSystemAccessRule]::new($who, 'FullControl', 'ContainerInherit,ObjectInherit', 'None', 'Allow')
        $acl.AddAccessRule($rule)
    }
    [IO.Directory]::CreateDirectory($p, $acl) | Out-Null
}
$item = [IO.DirectoryInfo]::new($p)
if (!$item.Exists -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
$acl = [IO.Directory]::GetAccessControl($p)
$owner = ([Security.Principal.NTAccount]$acl.Owner).Translate([Security.Principal.SecurityIdentifier]).Value
if ($owner -ne $current.Value -or !$acl.AreAccessRulesProtected) { exit 1 }
foreach ($rule in $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
    if ($rule.AccessControlType -eq 'Allow' -and $rule.IdentityReference.Value -notin $trusted) { exit 1 }
}

exit 0
