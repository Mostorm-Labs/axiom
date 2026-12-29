# Shared by the runner and the independently provisioned Axiom desktop task.
$endpointRoot = Join-Path $env:ProgramData 'AxiomDesktopV1'
$ticketPath = Join-Path $endpointRoot 'inbox\active.txt'
$endpointName = 'AxiomDesktopV1'
$endpointArguments = '-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "' + $endpointRoot + '\desktop-entry.ps1"'

function Assert-EndpointPath($path, [bool]$directory) {
    $entry = Get-Item -LiteralPath $path -Force -ErrorAction Stop
    if ($entry.PSIsContainer -ne $directory -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Unexpected desktop endpoint path'
    }
}

function Read-DesktopTicket([string]$text, [long]$now) {
    if ($text -cnotmatch '\A([0-9a-f]{32}):([1-9][0-9]{0,19}):([0-9a-f]{40}):([0-9A-F]{64}):([0-9A-F]{64}):([0-9]{10})\z') {
        throw 'Invalid desktop ticket'
    }
    $remaining = [long]$Matches[6] - $now
    if ($remaining -le 0 -or $remaining -gt 120) { throw 'Expired desktop ticket' }
    return @{id=$Matches[1];run=$Matches[2];revision=$Matches[3];packet=$Matches[4];launcher=$Matches[5]}
}

function Assert-DesktopRequest($ticket,$request) {
    if ($ticket.run -cne $request.run -or $ticket.run -cne $request.parent -or
        $ticket.revision -cne $request.revision -or $ticket.revision -cne $request.workflow -or
        $request.attempt -cne '1' -or $request.visual -isnot [bool] -or !$request.visual) {
        throw 'Wrong desktop batch'
    }
}

# The caller supplies the session-approved SID, never the service identity.
function Resolve-EndpointAccount([string]$name) {
    return [Security.Principal.NTAccount]::new($name).Translate([Security.Principal.SecurityIdentifier]).Value
}

function Get-PrincipalStatus($definition,$expectedUser) {
    try { $value = $definition.Principal.UserId } catch { return 'read-error' }
    if ($null -eq $value) { return 'null' }
    if ($value -isnot [string]) { return 'non-string' }
    if ([string]::IsNullOrWhiteSpace($value)) { return 'empty' }
    if ($expectedUser -isnot [string] -or $expectedUser -cnotmatch '\AS-1-5-21-\d+-\d+-\d+-\d+\z') { return 'bad-target' }
    if ($value -ceq $expectedUser) { return 'sid' }
    if ($value -match '^S-1-') { return 'different-sid' }
    if ($value.Trim() -cne $value -or $value -match '[\x00-\x1f/@]') { return 'invalid-name' }
    try {
        if ($value -match '\A[^\\]+\\[^\\]+\z') {
            $kind = 'qualified'
        } elseif ($value -notmatch '\\' -and $env:COMPUTERNAME) {
            # A short name must resolve identically both locally and via Windows lookup.
            $local = Resolve-EndpointAccount "$env:COMPUTERNAME\$value"
            if ($local -isnot [string] -or $local -cne $expectedUser) { return 'ambiguous' }
            $kind = 'local'
        } else { return 'invalid-name' }
        $resolved = Resolve-EndpointAccount $value
        if ($resolved -isnot [string]) { return 'ambiguous' }
        if ($resolved -cne $expectedUser) { return 'different-account' }
        return $kind
    } catch { return 'unresolved' }
}

function Assert-TaskPolicy($definition,$expectedUser) {
    $status = Get-PrincipalStatus $definition $expectedUser
    Write-Host "policy principal $status"
    if ($status -cnotin 'sid','qualified','local') { throw 'Unexpected desktop identity' }
    $action = $definition.Actions.Item(1)
    $settings = $definition.Settings
    $argsExpected = $endpointArguments
    if ($definition.Actions.Count -ne 1 -or $action.Type -ne 0 -or
        $action.Path -ine "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -or
        $action.Arguments -cne $argsExpected -or $action.WorkingDirectory -ine $endpointRoot -or
        $definition.Triggers.Count -ne 0 -or $definition.Principal.LogonType -ne 3 -or
        $definition.Principal.RunLevel -ne 0 -or
        !$settings.AllowDemandStart -or $settings.MultipleInstances -ne 2 -or
        $settings.ExecutionTimeLimit -ne 'PT22M' -or $settings.RestartCount -ne 0) {
        throw 'Unexpected desktop task policy'
    }
}

function Get-DesktopEndpoint($folder,$sid) {
    try {
        Assert-EndpointPath $endpointRoot $true
        Assert-EndpointPath (Join-Path $endpointRoot 'inbox') $true
        foreach ($file in 'endpoint.ps1','desktop-entry.ps1','Run-Axiom-SDK.cmd.in') {
            $installed = Join-Path $endpointRoot $file
            Assert-EndpointPath $installed $false
            if ((Get-FileHash -LiteralPath $installed).Hash -cne
                (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $file)).Hash) {
                throw 'Version mismatch'
            }
        }
        $task = $folder.GetTask($endpointName)
        $definition = $task.Definition
        Assert-TaskPolicy $definition $sid
    } catch { throw 'Axiom desktop endpoint missing, inaccessible or incompatible' }
    $instances = $task.GetInstances(0)
    if ($task.State -ne 3 -or $null -eq $instances -or $instances.Count -ne 0 -or (Test-Path -LiteralPath $ticketPath)) {
        throw 'Axiom desktop endpoint busy or stale'
    }
    return $task
}

function Stop-DesktopInstance($instance,$folder) {
    $instance.Stop()
    for ($i=0; $i -lt 20; $i++) {
        $current = $folder.GetTask($endpointName)
        if ($current.State -eq 3 -and $current.GetInstances(0).Count -eq 0) { return }
        Start-Sleep -Seconds 1
    }
    throw 'Could not confirm desktop exit'
}

function Invoke-DesktopEndpoint($task,$folder) {
    $expires = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 120
    $ticket = ($env:PACKET_ID,$env:GITHUB_RUN_ID,$env:GITHUB_SHA,$env:PACKET_SHA,$env:LAUNCHER_SHA,$expires) -join ':'
    $null = Read-DesktopTicket $ticket ($expires - 120)
    # Exclusive creation. Only this handle owns cleanup, including runner exit.
    $lease = [IO.FileStream]::new($ticketPath,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,
        [IO.FileShare]::Read,4096,[IO.FileOptions]::DeleteOnClose)
    $instance = $null
    try {
        $bytes = [Text.Encoding]::ASCII.GetBytes($ticket)
        $lease.Write($bytes,0,$bytes.Length)
        $lease.Flush()
        $deadline = [DateTime]::UtcNow.AddMinutes(23)
        $instance = $task.RunEx($null,4,1,$null)
        if (!$instance) { throw 'Desktop start rejected' }
        if ($env:GITHUB_JOB -cin 'rehearse','build-windows') {
            [IO.File]::WriteAllText("$env:EVIDENCE/instance.txt",([guid]$instance.InstanceGuid).ToString())
        }
        Write-Host '::notice::Started preinstalled Axiom desktop task'
        do {
            Start-Sleep -Seconds 3
            $current = $folder.GetTask($endpointName)
            if ([DateTime]::UtcNow -ge $deadline) { throw 'Desktop execution timed out' }
        } while ($current.State -in 2,4)
        $instance = $null
        if ($current.State -ne 3 -or $current.LastTaskResult -ne 0) { throw 'Desktop endpoint failed' }
    } finally {
        $lease.Dispose()
        # Never stop another invocation or delete the installed task.
        if ($instance) {
            try { Stop-DesktopInstance $instance $folder }
            catch { $env:AXIOM_EXIT_UNCONFIRMED = 'true'; throw }
        }
    }
}

function Stop-RecordedInstance($folder,$dir) {
    $task = $folder.GetTask($endpointName)
    $instances = $task.GetInstances(0)
    if ($null -eq $instances -or $instances.Count -gt 1) { throw 'Cannot establish ownership' }
    if ($instances.Count -eq 1) {
        $identity = Join-Path $dir 'instance.txt'
        Assert-EndpointPath $identity $false
        $instance = $instances.Item(1)
        if ([guid]$instance.InstanceGuid -ne [guid][IO.File]::ReadAllText($identity)) { throw 'Foreign instance' }
        Stop-DesktopInstance $instance $folder
    }
    if ($folder.GetTask($endpointName).State -ne 3 -or (Test-Path -LiteralPath $ticketPath)) { throw 'Endpoint busy' }
}
