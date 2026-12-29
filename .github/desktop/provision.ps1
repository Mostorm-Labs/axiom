# Local installation only registers a triggerless task. Keep the query
# fail-closed, but reserve the text veto for removal and active probes.
function Get-EndpointIdleStatus($folder, [bool]$localInstall, [bool]$removing) {
    $names = 'python.exe','ctest.exe','axiom_windows_public_adapter_tests.exe','axiom_example.exe',
             'axiom_c_loader.exe','axiom_bridge_tests.exe','axiom_nearhub_consumer.exe'
    $filter = "SessionId = 1 AND (" + (($names | ForEach-Object { "Name = '$_'" }) -join ' OR ') + ')'
    $workers = @(Get-CimInstance Win32_Process -Filter $filter -Property ExecutablePath -ErrorAction Stop)
    if (!(Test-AxiomWorkersIdle $workers)) { return 'workers' }
    if (!(Test-AxiomTasksIdle $folder)) { return 'tasks' }
    $marker = "CommandLine LIKE '%Invoke-NearCastRxDesktopTests.ps1%'"
    try {
        $matchesFound = @(Get-CimInstance Win32_Process -Filter $marker -Property ProcessId -ErrorAction Stop)
    } catch { return 'marker-query' }
    if (!$matchesFound.Count) { return 'clear' }
    if ($localInstall -and !$removing) { return 'local-marker' }
    return 'marker-present'
}

# CI-01 only. No credential, command or payload parameters.
$endpointFiles = 'endpoint.ps1','desktop-entry.ps1','Run-Axiom-SDK.cmd.in'
$marker = 'Axiom CI-01 desktop endpoint v1'
# Only literal stages and categories may reach the job log. Keep the first
# failure separate from any later rollback error.
$script:installStep = 'begin'
$script:installFailure = $null
$script:rollbackState = 'not-entered'
function Get-InstallReason($exception) {
    $cause = $exception.GetBaseException()
    if ($cause -is [UnauthorizedAccessException] -or $cause.HResult -eq -2147024891) { return 'access-denied' }
    if ($cause.HResult -in -2147024894,-2147024893) { return 'not-found' }
    if ($cause -is [Runtime.InteropServices.COMException]) { return 'scheduler-error' }
    if ($cause -is [IO.IOException]) { return 'io-error' }
    if ($cause -is [ArgumentException] -or $cause -is [Management.Automation.MethodException]) { return 'invalid-argument' }
    return 'unavailable'
}
function Get-InstallDiagnostic($exception) {
    $first = $script:installFailure
    if (!$first) { $first = "$script:installStep $(Get-InstallReason $exception)" }
    $rollback = $script:rollbackState
    if ($rollback -in 'task','files') { $rollback += "-failed $(Get-InstallReason $exception)" }
    return "$first rollback=$rollback"
}

function Get-InstallPlan($directoryPresent,$taskPresent,$owned,$busy) {
    if ($busy) { $script:installStep = 'busy'; throw 'Busy endpoint' }
    if (!$directoryPresent -and !$taskPresent) { return 'create' }
    if ($directoryPresent -and $taskPresent -and $owned) { return 'verify' }
    $script:installStep = 'foreign-or-partial'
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

function New-EndpointDefinition($scheduler,$desktop) {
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
    return $definition
}

function Get-EndpointSecurity($service) {
    return "D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;$service)"
}

function Install-AxiomEndpoint($scheduler,$folder,$service,$desktop,[switch]$Remove,[switch]$VerifyOnly) {
    $script:installStep = 'directory-query'
    $inbox = Join-Path $endpointRoot 'inbox'
    $present = Test-Path -LiteralPath $endpointRoot
    $existing = $null
    $script:installStep = 'task-query'
    try { $existing = $folder.GetTask($endpointName) } catch {
        if ($_.Exception.GetBaseException().HResult -ne -2147024894) { throw }
    }
    $script:installStep = 'inventory'
    $plan = Get-InstallPlan $present ($null -ne $existing) ($existing.Definition.RegistrationInfo.Description -ceq $marker) ($existing -and $existing.State -ne 3)
    if ($plan -eq 'verify') {
        $script:installStep = 'endpoint-verify'
        $null = Get-DesktopEndpoint $folder $desktop
        foreach ($path in $endpointRoot,$inbox) {
            $script:installStep = 'directory-acl-build'
            $expected = New-EndpointAcl $service $desktop ($path -eq $inbox)
            $script:installStep = 'directory-acl-read'
            $actual = Get-Acl -LiteralPath $path
            $script:installStep = 'directory-acl-compare'
            if (!$actual.AreAccessRulesProtected -or
                ($actual.GetSecurityDescriptorSddlForm('Access') -replace '^D:[A-Z]*','') -cne
                ($expected.GetSecurityDescriptorSddlForm('Access') -replace '^D:[A-Z]*','')) {
                throw 'Deployment ACL mismatch'
            }
        }
        foreach ($file in $endpointFiles) {
            $script:installStep = 'file-acl-read'
            $fileAcl = Get-Acl -LiteralPath (Join-Path $endpointRoot $file)
            $script:installStep = 'file-acl-compare'
            if ($fileAcl.AreAccessRulesProtected -or @($fileAcl.Access | Where-Object { !$_.IsInherited }).Count) {
                throw 'Unexpected explicit file permissions'
            }
        }
        $script:installStep = 'contents-check'
        if (@(Get-ChildItem -LiteralPath $inbox -Force).Count -or
            @(Get-ChildItem -LiteralPath $endpointRoot -Force).Count -ne 4) { throw 'Unexpected contents' }
        if (!$Remove) { return 'existing' }
        $folder.DeleteTask($endpointName,0)
        foreach ($file in $endpointFiles) { [IO.File]::Delete((Join-Path $endpointRoot $file)) }
        [IO.Directory]::Delete($inbox)
        [IO.Directory]::Delete($endpointRoot)
        return
    }
    if ($VerifyOnly) { $script:installStep = 'missing-endpoint'; throw 'Installation disappeared' }
    if ($Remove) { return }
    $script:installStep = 'stage-path'
    $stage = Join-Path $env:ProgramData ('AxiomSetup-' + [guid]::NewGuid().ToString('N'))
    $stageOwned = $false
    $created = $false
    $registered = $null
    try {
        if (Test-Path -LiteralPath $stage) { throw 'Stage collision' }
        $script:installStep = 'stage-acl'
        $temporary = New-EndpointAcl $service $desktop $false
        if (!$LocalSetup) {
            $temporary.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
                [Security.Principal.SecurityIdentifier]::new($service),'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
        }
        $script:installStep = 'stage-create'
        $null = [IO.Directory]::CreateDirectory($stage,$temporary)
        $stageOwned = $true
        $script:installStep = 'stage-verify'
        Assert-EndpointPath $stage $true
        $script:installStep = 'inbox-create'
        $null = [IO.Directory]::CreateDirectory((Join-Path $stage 'inbox'),(New-EndpointAcl $service $desktop $true))
        foreach ($file in $endpointFiles) {
            $script:installStep = 'file-copy'
            $source = Join-Path $PSScriptRoot $file
            Assert-EndpointPath $source $false
            [IO.File]::Copy($source,(Join-Path $stage $file))
        }
        $script:installStep = 'directory-move'
        [IO.Directory]::Move($stage,$endpointRoot)
        $created = $true
        $script:installStep = 'task-definition'
        $definition = New-EndpointDefinition $scheduler $desktop
        $script:installStep = 'task-policy'
        Assert-TaskPolicy $definition $desktop
        $script:installStep = 'task-descriptor'
        $security = Get-EndpointSecurity $service
        # TASK_CREATE | TASK_DONT_ADD_PRINCIPAL_ACE. No update or elevated token.
        $script:installStep = 'task-register'
        $registered = $folder.RegisterTaskDefinition($endpointName,$definition,18,$desktop,$null,3,$security)
        $script:installStep = 'directory-seal'
        [IO.Directory]::SetAccessControl($endpointRoot,(New-EndpointAcl $service $desktop $false))
        $null = Install-AxiomEndpoint $scheduler $folder $service $desktop -VerifyOnly
        return 'created'
    } catch {
        $script:installFailure = "$script:installStep $(Get-InstallReason $_.Exception)"
        $script:rollbackState = 'no-owned-stage'
        if ($registered) {
            $script:rollbackState = 'task'
            if ($registered.State -ne 3 -or $registered.Definition.RegistrationInfo.Description -cne $marker) { throw }
            $folder.DeleteTask($endpointName,0)
        }
        $owned = if ($created) { $endpointRoot } else { $stage }
        if ($stageOwned -and (Test-Path -LiteralPath $owned)) {
            $script:rollbackState = 'files'
            Assert-EndpointPath $owned $true
            foreach ($file in $endpointFiles) { [IO.File]::Delete((Join-Path $owned $file)) }
            $queue = Join-Path $owned 'inbox'
            if (Test-Path -LiteralPath $queue) { [IO.Directory]::Delete($queue) }
            [IO.Directory]::Delete($owned)
            $script:rollbackState = 'removed'
        }
        throw
    }
}

function Confirm-AxiomEndpoint($task,$folder,[bool]$cancel) {
    $step = 'generate'
    $stream = $instance = $null
    $observed = 'not-checked'
    $close = $stop = $ticket = 'not-run'
    $failure = $null
    try {
        $challenge = Get-Random -Minimum 100000 -Maximum 999999
        $mode = if ($cancel) { 'stop' } else { 'check' }
        $step = 'create'
        $stream = [IO.FileStream]::new($ticketPath,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read,4096,[IO.FileOptions]::DeleteOnClose)
        $step = 'write'
        $bytes = [Text.Encoding]::ASCII.GetBytes("$mode-$challenge")
        $stream.Write($bytes,0,$bytes.Length)
        $step = 'flush'
        $stream.Flush()
        $step = 'run-call'
        $instance = $task.RunEx($null,4,1,$null)
        $step = 'run-return'
        if (!$instance) { throw 'Cannot start endpoint' }
        for ($i=0; $i -lt 30; $i++) {
            $step = if ($i) { 'wait' } else { 'first-wait' }
            Start-Sleep -Seconds 1
            $step = 'read-state'
            $current = $folder.GetTask($endpointName)
            $state = $current.State
            if ($cancel -and $state -eq 4) {
                $step = 'stop-probe'
                Stop-DesktopInstance $instance $folder
                $instance = $null
                break
            }
            $step = 'read-result'
            if (!$cancel -and $state -eq 3 -and $current.LastTaskResult -eq $challenge) {
                $instance = $null
                break
            }
        }
        $step = 'timeout'
        if ($i -ge 30) { throw "Endpoint acceptance failed" }
    } catch {
        $reason = if ($step -eq 'create' -and $_.FullyQualifiedErrorId -eq 'MethodCountCouldNotFindBest') {
            'ambiguous-overload'
        } else { Get-InstallReason $_.Exception }
        $failure = "$step $reason"

    } finally {
        if ($null -ne $stream) {
            try { $stream.Dispose(); $close = 'ok' }
            catch { $close = Get-InstallReason $_.Exception }
        }
        if ($instance) {
            try { Stop-DesktopInstance $instance $folder; $stop = 'ok' }
            catch { $stop = Get-InstallReason $_.Exception }
        }
        if ($step -in 'run-call','run-return' -and $null -eq $instance) {
            $observed = 'unknown'
            try {
                $current = $folder.GetTask($endpointName)
                $running = $current.GetInstances(0)
                if ($null -ne $running -and $null -ne $running.Count) {
                    if ($running.Count -gt 0) { $observed = 'present' }
                    elseif ($running.Count -eq 0 -and $current.State -eq 3) { $observed = 'none-seen' }
                }
            } catch { $observed = 'unknown' }
        }
        try {
            $ticket = if (Test-Path -LiteralPath $ticketPath -ErrorAction Stop) { 'present' } else { 'absent' }
        } catch { $ticket = 'unknown' }
    }
    if (!$failure -and ($close -ne 'ok' -or $stop -ne 'not-run' -or $ticket -ne 'absent')) {
        $failure = 'cleanup incomplete'
    }
    if ($failure) {
        Write-Host "Probe $failure close=$close stop=$stop ticket=$ticket instances=$observed"
        throw 'Probe failed'
    }
}
