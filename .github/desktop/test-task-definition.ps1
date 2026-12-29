# Hosted regression only. No scheduler folder, registration or task execution.
$ErrorActionPreference = 'Stop'
$stage = 'host'
try {
    if ($env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or $PSVersionTable.PSEdition -ne 'Desktop' -or
        $PSVersionTable.PSVersion.Major -ne 5 -or $PSVersionTable.PSVersion.Minor -ne 1) { throw 'host' }
    . "$PSScriptRoot/endpoint.ps1"
    . "$PSScriptRoot/provision.ps1"
    $stage = 'fixture'
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $sid = $identity.User.Value
    $endpointRoot = $env:TEMP
    $endpointArguments = '-NoProfile -NonInteractive -Command "exit 0"'
    $stage = 'descriptor'
    $security = Get-EndpointSecurity $sid
    if ($security -cne ('D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;' + $sid + ')')) { throw 'descriptor' }
    $null = [Security.AccessControl.RawSecurityDescriptor]::new($security)
    Write-Host 'descriptor pass'
    $stage = 'connect'
    $scheduler = New-Object -ComObject Schedule.Service
    $scheduler.Connect()
    $stage = 'definition'
    # Observe the original setter sequence independently of the production assertion.
    $probe = $scheduler.NewTask(0)
    $probe.Principal.UserId = $sid
    Write-Host "after-user $(Get-PrincipalStatus $probe $sid)"
    $probe.Principal.LogonType = 3
    Write-Host "after-logon $(Get-PrincipalStatus $probe $sid)"
    $probe.Principal.RunLevel = 0
    Write-Host "after-level $(Get-PrincipalStatus $probe $sid)"
    # Diagnostic comparison only. Never substitute it for the tested definition.
    try {
        $named = New-EndpointDefinition $scheduler $identity.Name
        Write-Host "name-input $(Get-PrincipalStatus $named $sid)"
    } catch { Write-Host 'name-input construction-error' }
    $definition = New-EndpointDefinition $scheduler $sid
    Write-Host 'definition pass'

    # Collect independent field diagnostics even if production stops on the first one.
    $checks = [ordered]@{
        'action-count' = { $definition.Actions.Count -eq 1 }
        'action-index' = { $null -ne $definition.Actions.Item(1) }
        'action-type' = { $definition.Actions.Item(1).Type -eq 0 }
        'action-path' = { $definition.Actions.Item(1).Path -ieq "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" }
        'arguments' = { $definition.Actions.Item(1).Arguments -ceq $endpointArguments }
        'working-directory' = { $definition.Actions.Item(1).WorkingDirectory -ieq $endpointRoot }
        'triggers' = { $definition.Triggers.Count -eq 0 }
        'logon-type' = { $definition.Principal.LogonType -eq 3 }
        'run-level' = { $definition.Principal.RunLevel -eq 0 }
        'demand' = { $definition.Settings.AllowDemandStart -eq $true }
        'instances' = { $definition.Settings.MultipleInstances -eq 2 }
        'duration' = { $definition.Settings.ExecutionTimeLimit -eq 'PT22M' }
        'restart' = { $definition.Settings.RestartCount -eq 0 }
    }
    $failed = $false
    foreach ($field in $checks.Keys) {
        try {
            if (& $checks[$field]) { continue }
            $reason = 'mismatch'
            if ($field -eq 'duration') {
                try {
                    if ([Xml.XmlConvert]::ToTimeSpan($definition.Settings.ExecutionTimeLimit) -eq [TimeSpan]::FromMinutes(22)) {
                        $reason = 'normalized-duration'
                    }
                } catch { $reason = 'invalid-duration' }
            }
        } catch { $reason = 'read-error' }
        Write-Host "policy $field $reason"
        $failed = $true
    }
    $stage = 'production-policy'
    Assert-TaskPolicy $definition $sid
    if ($failed) { throw 'fields' }
    Write-Host 'policy pass'
    $stage = 'negative-policy'
    $definition.Settings.MultipleInstances = 0
    $rejected = $false
    try { Assert-TaskPolicy $definition $sid } catch { $rejected = $true }
    if (!$rejected) { throw 'unexpected value accepted' }
    Write-Host 'negative-policy pass'
} catch {
    Write-Host "::error::Desktop definition $stage failed"
    exit 1
}
