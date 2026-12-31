$ErrorActionPreference = 'Stop'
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
