# CI-01 only. No credential, command or payload parameters.
$endpointFiles = 'endpoint.ps1','desktop-entry.ps1','Run-Axiom-SDK.cmd.in'
$marker = 'Axiom CI-01 desktop endpoint v1'
function Get-InstallPlan($directoryPresent,$taskPresent,$owned,$busy) {
    if ($busy) { throw 'Busy endpoint' }
    if (!$directoryPresent -and !$taskPresent) { return 'create' }
    if ($directoryPresent -and $taskPresent -and $owned) { return 'verify' }
    throw 'Foreign or incomplete installation'
}

function New-EndpointAcl($service,$desktop,[bool]$inbox) {
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    foreach ($principal in 'S-1-5-18','S-1-5-32-544',$service,$desktop) {
        $rights = if ($principal -in 'S-1-5-18','S-1-5-32-544') { 'FullControl' }
                  elseif ($inbox -and $principal -eq $service) { 'ReadAndExecute,CreateFiles' }
                  else { 'ReadAndExecute' }
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
            [Security.Principal.SecurityIdentifier]::new($principal),$rights,'ContainerInherit,ObjectInherit','None','Allow'))
    }
    if ($inbox) {
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
            [Security.Principal.SecurityIdentifier]::new($service),'Modify','ObjectInherit','InheritOnly','Allow'))
    }
    return $acl
}

function Install-AxiomEndpoint($scheduler,$folder,$service,$desktop,[switch]$Remove,[switch]$VerifyOnly) {
    $inbox = Join-Path $endpointRoot 'inbox'
    $present = Test-Path -LiteralPath $endpointRoot
    $existing = $null
    try { $existing = $folder.GetTask($endpointName) } catch {
        if ($_.Exception.GetBaseException().HResult -ne -2147024894) { throw }
    }
    $plan = Get-InstallPlan $present ($null -ne $existing) ($existing.Definition.RegistrationInfo.Description -ceq $marker) ($existing -and $existing.State -ne 3)
    if ($plan -eq 'verify') {
        $null = Get-DesktopEndpoint $folder $desktop
        foreach ($path in $endpointRoot,$inbox) {
            $expected = New-EndpointAcl $service $desktop ($path -eq $inbox)
            $actual = Get-Acl -LiteralPath $path
            if (!$actual.AreAccessRulesProtected -or
                ($actual.GetSecurityDescriptorSddlForm('Access') -replace '^D:[A-Z]*','') -cne
                ($expected.GetSecurityDescriptorSddlForm('Access') -replace '^D:[A-Z]*','')) {
                throw 'Deployment ACL mismatch'
            }
        }
        foreach ($file in $endpointFiles) {
            $fileAcl = Get-Acl -LiteralPath (Join-Path $endpointRoot $file)
            if ($fileAcl.AreAccessRulesProtected -or @($fileAcl.Access | Where-Object { !$_.IsInherited }).Count) {
                throw 'Unexpected explicit file permissions'
            }
        }
        if (@(Get-ChildItem -LiteralPath $inbox -Force).Count -or
            @(Get-ChildItem -LiteralPath $endpointRoot -Force).Count -ne 4) { throw 'Unexpected contents' }
        if (!$Remove) { return 'existing' }
        $folder.DeleteTask($endpointName,0)
        foreach ($file in $endpointFiles) { [IO.File]::Delete((Join-Path $endpointRoot $file)) }
        [IO.Directory]::Delete($inbox)
        [IO.Directory]::Delete($endpointRoot)
        return
    }
    if ($VerifyOnly) { throw 'Installation disappeared' }
    if ($Remove) { return }
    $stage = Join-Path $env:ProgramData ('AxiomSetup-' + [guid]::NewGuid().ToString('N'))
    $stageOwned = $false
    $created = $false
    $registered = $null
    try {
        if (Test-Path -LiteralPath $stage) { throw 'Stage collision' }
        $temporary = New-EndpointAcl $service $desktop $false
        if (!$LocalSetup) {
            $temporary.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
                [Security.Principal.SecurityIdentifier]::new($service),'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
        }
        $null = [IO.Directory]::CreateDirectory($stage,$temporary)
        $stageOwned = $true
        Assert-EndpointPath $stage $true
        $null = [IO.Directory]::CreateDirectory((Join-Path $stage 'inbox'),(New-EndpointAcl $service $desktop $true))
        foreach ($file in $endpointFiles) {
            $source = Join-Path $PSScriptRoot $file
            Assert-EndpointPath $source $false
            [IO.File]::Copy($source,(Join-Path $stage $file))
        }
        [IO.Directory]::Move($stage,$endpointRoot)
        $created = $true
        $definition = $scheduler.NewTask(0)
        $definition.RegistrationInfo.Description = $marker
        $definition.Principal.UserId = $desktop
        $definition.Principal.LogonType = 3
        $definition.Principal.RunLevel = 0
        $definition.Settings.MultipleInstances = 2
        $definition.Settings.ExecutionTimeLimit = 'PT22M'
        $definition.Settings.AllowDemandStart = $true
        $definition.Settings.DisallowStartIfOnBatteries = $false
        $definition.Settings.StopIfGoingOnBatteries = $false
        $action = $definition.Actions.Create(0)
        $action.Path = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
        $action.Arguments = $endpointArguments
        $action.WorkingDirectory = $endpointRoot
        Assert-TaskPolicy $definition $desktop
        $security = "D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;$service)"
        # TASK_CREATE | TASK_DONT_ADD_PRINCIPAL_ACE. No update or elevated token.
        $registered = $folder.RegisterTaskDefinition($endpointName,$definition,18,$desktop,$null,3,$security)
        [IO.Directory]::SetAccessControl($endpointRoot,(New-EndpointAcl $service $desktop $false))
        $null = Install-AxiomEndpoint $scheduler $folder $service $desktop -VerifyOnly
        return 'created'
    } catch {
        if ($registered) {
            if ($registered.State -ne 3 -or $registered.Definition.RegistrationInfo.Description -cne $marker) { throw }
            $folder.DeleteTask($endpointName,0)
        }
        $owned = if ($created) { $endpointRoot } else { $stage }
        if ($stageOwned -and (Test-Path -LiteralPath $owned)) {
            Assert-EndpointPath $owned $true
            foreach ($file in $endpointFiles) { [IO.File]::Delete((Join-Path $owned $file)) }
            $queue = Join-Path $owned 'inbox'
            if (Test-Path -LiteralPath $queue) { [IO.Directory]::Delete($queue) }
            [IO.Directory]::Delete($owned)
        }
        throw
    }
}

function Confirm-AxiomEndpoint($task,$folder,[bool]$cancel) {
    $challenge = Get-Random -Minimum 100000 -Maximum 999999
    $mode = if ($cancel) { 'stop' } else { 'check' }
    $stream = [IO.FileStream]::new($ticketPath,'CreateNew','Write','Read',4096,[IO.FileOptions]::DeleteOnClose)
    $instance = $null
    try {
        $bytes = [Text.Encoding]::ASCII.GetBytes("$mode-$challenge")
        $stream.Write($bytes,0,$bytes.Length)
        $stream.Flush()
        $instance = $task.RunEx($null,4,1,$null)
        if (!$instance) { throw 'Cannot start endpoint' }
        for ($i=0; $i -lt 30; $i++) {
            Start-Sleep -Seconds 1
            $current = $folder.GetTask($endpointName)
            if ($cancel -and $current.State -eq 4) {
                Stop-DesktopInstance $instance $folder
                $instance = $null
                return
            }
            if (!$cancel -and $current.State -eq 3 -and $current.LastTaskResult -eq $challenge) {
                $instance = $null
                return
            }
        }
        throw 'Endpoint acceptance failed'
    } finally {
        $stream.Dispose()
        if ($instance) { Stop-DesktopInstance $instance $folder }
        if (Test-Path -LiteralPath $ticketPath) { throw 'Probe request remains' }
    }
}
