# Per-run CI-01 workspace, created exclusively outside the shared runner temp.
param([Parameter(Mandatory)][ValidateSet('create','cleanup')][string]$Action)
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_NAME -cne 'windows-ci-01' -or $env:GITHUB_JOB -cne 'build-windows' -or
    $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$' -or $env:GITHUB_RUN_ATTEMPT -cnotmatch '^[1-9][0-9]*$') { throw 'Invalid workspace context' }
if (!$env:ProgramData -or ![IO.Path]::IsPathRooted($env:ProgramData) -or
    $env:GITHUB_SHA -cnotmatch '^[0-9a-f]{40}$') { throw 'Invalid workspace base' }
$parent = Get-Item -LiteralPath $env:ProgramData -Force
for ($item = $parent; $item; $item = $item.Parent) {
    if (!($item.Attributes -band [IO.FileAttributes]::Directory) -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Unsafe workspace ancestor' }
}
$binding = "1306396623/$($env:GITHUB_RUN_ID)/$($env:GITHUB_RUN_ATTEMPT)/$($env:GITHUB_SHA)"
$hash = [Security.Cryptography.SHA256]::Create()
try { $identifier = ([BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::ASCII.GetBytes($binding)))).Replace('-','').Substring(0,32).ToLowerInvariant() }
finally { $hash.Dispose() }
$root = Join-Path $parent.FullName ("AxiomUI-$identifier")
if ([IO.Path]::GetDirectoryName($root) -ine $parent.FullName) { throw 'Invalid workspace scope' }
function Remove-Owned($item) {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unsafe workspace entry' }
    if ($item.PSIsContainer) {
        foreach ($child in (Get-ChildItem -Force -LiteralPath $item.FullName)) { Remove-Owned $child }
        [IO.Directory]::Delete($item.FullName, $false)
    } else { Remove-Item -LiteralPath $item.FullName -Force }
}
if ($Action -ceq 'cleanup') {
    if (!$env:AXIOM_WINDOWS_RUN_ROOT -or $env:AXIOM_WINDOWS_RUN_ROOT -ine $root) { throw 'Invalid workspace cleanup' }
    if (Test-Path -LiteralPath $root) { Remove-Owned (Get-Item -LiteralPath $root -Force) }
    if (Test-Path -LiteralPath $root) { throw 'Incomplete workspace cleanup' }
    return
}
# Resolve and verify the same desktop identity that readiness will recheck before signing.
. "$PSScriptRoot/compatibility.ps1"
$sid = Resolve-AxiomSetting $env:AXIOM_UI_SID (Get-AxiomMachineDesktopSid) { Get-RxDesktopSid }
if ($sid -cnotmatch '^S-1-5-21-\d+-\d+-\d+-\d+$') { throw 'Invalid desktop identity' }
Initialize-AxiomConsole
$state = @{}
if (!(Wait-AxiomConsole) -or (Get-SessionStatus $state) -cne 'SESSION_CONFIRMED' -or
    $state.owner -cne $sid -or !(Test-OrdinaryDesktop $sid) -or
    $sid -ceq [Security.Principal.WindowsIdentity]::GetCurrent().User.Value) { throw 'Desktop identity unavailable' }
# CreateDirectoryW is atomic and fails if a file or directory already exists.
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class AxiomExclusiveDirectory {
  [StructLayout(LayoutKind.Sequential)] public struct SecurityAttributes {
    public int length; public IntPtr descriptor; [MarshalAs(UnmanagedType.Bool)] public bool inherit;
  }
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  [return: MarshalAs(UnmanagedType.Bool)] public static extern bool CreateDirectory(string path, ref SecurityAttributes attributes);
}
'@
$acl = [Security.AccessControl.DirectorySecurity]::new()
$acl.SetAccessRuleProtection($true, $false)
$current = [Security.Principal.WindowsIdentity]::GetCurrent().User
$acl.SetOwner($current)
$acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
    [Security.Principal.SecurityIdentifier]::new($sid), 'ReadAndExecute', 'None', 'None', 'Allow'))
foreach ($sid in @($current.Value, 'S-1-5-18', 'S-1-5-32-544') | Select-Object -Unique) {
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        [Security.Principal.SecurityIdentifier]::new($sid), 'FullControl', 'ContainerInherit,ObjectInherit', 'None', 'Allow'))
}
$bytes = $acl.GetSecurityDescriptorBinaryForm()
$descriptor = [Runtime.InteropServices.Marshal]::AllocHGlobal($bytes.Length)
$owned = $false
try {
    [Runtime.InteropServices.Marshal]::Copy($bytes, 0, $descriptor, $bytes.Length)
    $attributes = [AxiomExclusiveDirectory+SecurityAttributes]::new()
    $attributes.length = [Runtime.InteropServices.Marshal]::SizeOf($attributes)
    $attributes.descriptor = $descriptor
    if (![AxiomExclusiveDirectory]::CreateDirectory($root, [ref]$attributes)) { throw 'Workspace creation failed' }
    $owned = $true
    $item = Get-Item -LiteralPath $root -Force
    if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Unsafe workspace' }
    "AXIOM_WINDOWS_RUN_ROOT=$root" | Out-File -FilePath $env:GITHUB_ENV -Encoding utf8 -Append
    "root=$root" | Out-File -FilePath $env:GITHUB_OUTPUT -Encoding utf8 -Append
} catch {
    if ($owned -and (Test-Path -LiteralPath $root)) { Remove-Owned (Get-Item -LiteralPath $root -Force) }
    throw
} finally { [Runtime.InteropServices.Marshal]::FreeHGlobal($descriptor) }
