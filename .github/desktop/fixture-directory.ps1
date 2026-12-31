function Assert-FixtureDirectory([string]$Root, [bool]$Create, [ref]$Phase) {
    if ($Create) {
        if (Test-Path -LiteralPath $root) { throw 'stale' }
        $Phase.Value = 'acl'
        $acl = [Security.AccessControl.DirectorySecurity]::new()
        $acl.SetAccessRuleProtection($true,$false)
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
            [Security.Principal.WindowsIdentity]::GetCurrent().User,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
        $Phase.Value = 'directory-create'
        [IO.Directory]::CreateDirectory($root,$acl) | Out-Null
    }
    $Phase.Value = 'directory-check'
    if ((Get-Item -LiteralPath $root).Attributes -band [IO.FileAttributes]::ReparsePoint -or
        @(Get-ChildItem -LiteralPath $root -Force).Count) { throw 'unsafe' }
    if ($env:GITHUB_JOB -ceq 'build-windows') { return }
    $current = [IO.Directory]::GetAccessControl($root)
    $rules = $current.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])
    if (!$current.AreAccessRulesProtected -or $rules.Count -ne 1 -or
        $rules[0].IdentityReference.Value -ne [Security.Principal.WindowsIdentity]::GetCurrent().User.Value -or
        $rules[0].AccessControlType -ne 'Allow' -or $rules[0].FileSystemRights -ne 'FullControl' -or
        [int]$rules[0].InheritanceFlags -ne 3 -or [int]$rules[0].PropagationFlags -ne 0) { throw 'unsafe' }
}
