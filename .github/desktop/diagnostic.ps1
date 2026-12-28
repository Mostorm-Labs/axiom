# Non-product samples only. The run directory must be fresh and service-private.
$ErrorActionPreference = 'Stop'
try {
    if ($env:GITHUB_JOB -cne 'diagnostic' -or $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA" -or
        $env:EXPECTED_SHA -cne $env:GITHUB_SHA -or $env:GITHUB_REF -cne 'refs/heads/luckievan/ci01-preinstalled' -or
        (git rev-parse HEAD) -cne $env:GITHUB_SHA) { throw 'scope' }
    $root = Join-Path $env:RUNNER_TEMP "sdk-$env:GITHUB_RUN_ID"
    if (Test-Path -LiteralPath $root) { throw 'stale' }
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        [Security.Principal.WindowsIdentity]::GetCurrent().User,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
    [IO.Directory]::CreateDirectory($root,$acl) | Out-Null
    if ((Get-Item -LiteralPath $root).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'redirect' }
    python -E -s -B .github/desktop/diagnostic.py
    if ($LASTEXITCODE) { throw 'failed' }
} catch { throw 'Fixed diagnostic batch failed' }
