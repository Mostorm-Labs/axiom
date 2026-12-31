"""Create and validate CI-01's private, per-run handoff directories."""
import os
from pathlib import Path
import subprocess

SCRIPT = r"""
$ErrorActionPreference = 'Stop'
$p = $env:AXIOM_PRIVATE_DIRECTORY
$parent = Get-Item -LiteralPath ([IO.Path]::GetDirectoryName($p)) -Force
if (!$parent.PSIsContainer -or ($parent.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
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
if (!(Test-Path -LiteralPath $p)) {
    $acl = New-Object Security.AccessControl.DirectorySecurity
    $acl.SetOwner($current)
    $acl.SetAccessRuleProtection($true, $false)
    foreach ($sid in $trusted) {
        $who = New-Object Security.Principal.SecurityIdentifier($sid)
        $rule = New-Object Security.AccessControl.FileSystemAccessRule($who, 'FullControl', 'ContainerInherit,ObjectInherit', 'None', 'Allow')
        $acl.AddAccessRule($rule)
    }
    [IO.Directory]::CreateDirectory($p, $acl) | Out-Null
}
$item = Get-Item -LiteralPath $p -Force
if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
$acl = [IO.Directory]::GetAccessControl($p)
$owner = ([Security.Principal.NTAccount]$acl.Owner).Translate([Security.Principal.SecurityIdentifier]).Value
if ($owner -ne $current.Value -or !$acl.AreAccessRulesProtected) { exit 1 }
foreach ($rule in $acl.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier])) {
    if ($rule.AccessControlType -eq 'Allow' -and $rule.IdentityReference.Value -notin $trusted) { exit 1 }
}
"""


def ensure(path):
    path = Path(path)
    env = {key: os.environ[key] for key in ('SystemRoot', 'TEMP', 'TMP') if key in os.environ}
    env['AXIOM_PRIVATE_DIRECTORY'] = str(path)
    shell = Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe'
    try:
        result = subprocess.run([shell, '-NoProfile', '-NonInteractive', '-Command', SCRIPT], env=env,
                                stdin=subprocess.DEVNULL, capture_output=True, timeout=15)
    except (OSError, subprocess.SubprocessError):
        raise ValueError('Cannot secure Windows handoff directory') from None
    if result.returncode or path.is_symlink() or path.is_junction() or not path.is_dir():
        raise ValueError('Cannot secure Windows handoff directory')
