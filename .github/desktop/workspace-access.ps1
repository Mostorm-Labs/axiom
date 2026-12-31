# Allow only the verified endpoint principal to traverse this run root. The
# grant does not inherit to private source, tools, SDK or signing inputs.
function Grant-AxiomWorkspaceTraversal($dir, [Security.Principal.SecurityIdentifier]$ui) {
    if (!$ui -or !$dir -or !(Test-Path -LiteralPath $dir -PathType Container) -or
        ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Invalid desktop workspace access'
    }
    # Windows PowerShell Set-Acl can also try to persist the audit section,
    # which requires SeSecurityPrivilege. Only read and persist the DACL.
    $acl = [IO.Directory]::GetAccessControl($dir, [Security.AccessControl.AccessControlSections]::Access)
    $rule = [Security.AccessControl.FileSystemAccessRule]::new(
        $ui,'ReadAttributes,Traverse','None','None','Allow')
    $acl.SetAccessRule($rule)
    [IO.Directory]::SetAccessControl($dir, $acl)
}

function Grant-AxiomPacketFile($path, $rights, [Security.Principal.SecurityIdentifier]$service,
                               [Security.Principal.SecurityIdentifier]$ui) {
    $acl = [Security.AccessControl.FileSecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($service,'FullControl','Allow'))
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($ui,$rights,'Allow'))
    [IO.File]::SetAccessControl($path,$acl)
}
