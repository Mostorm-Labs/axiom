param([switch]$CleanupOnly, [switch]$Preflight)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\require-runner.ps1"
if ($env:PACKET_ID -cnotmatch '^[0-9a-f]{32}$') { throw 'Invalid packet' }
$name = "AxiomUI-$env:PACKET_ID"
$dir = Join-Path $env:ProgramData $name
if ($env:GITHUB_JOB -ceq 'build-windows' -and $dir -ine $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'Foreign desktop workspace' }
$owner = "Axiom SDK $env:GITHUB_RUN_ID $env:GITHUB_SHA $env:PACKET_ID"
# Fixed labels only. A cleanup notice does not prove registration or execution.
function Trace-Handoff([string]$phase) {
    if ($env:RUNNER_NAME -ceq 'windows-ci-01' -and $env:GITHUB_JOB -cin 'rehearse','build-windows') {
        Write-Host "::notice::Desktop handoff entering $phase"
    }
}
$installed = $env:RUNNER_NAME -ceq 'windows-ci-01'
if ($CleanupOnly) { Trace-Handoff 'cleanup-connect' } else { Trace-Handoff 'scheduler-connect' }
if (!$installed -or !$CleanupOnly) {
    $scheduler = New-Object -ComObject 'Schedule.Service'
    $scheduler.Connect()
    $folder = $scheduler.GetFolder('\')
}

function Get-AxiomTask {
    try { return $folder.GetTask($name) }
    catch {
        if ($_.Exception.GetBaseException().HResult -ne -2147024894) { throw }
        return $null # HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
    }
}

function Remove-AxiomTask {
    $task = Get-AxiomTask
    if ($task) {
        if ($task.Definition.RegistrationInfo.Description -cne $owner) { throw 'Task ownership mismatch' }
        if ($task.State -in 2,4) { $task.Stop(0) }
        $folder.DeleteTask($name,0)
    }
    if (Get-AxiomTask) { throw 'Temporary desktop task remains' }
}

if ($CleanupOnly) {
    if (!$installed) {
        Trace-Handoff 'cleanup-task'
        Remove-AxiomTask
    }
    Trace-Handoff 'cleanup-packet'
    if (Test-Path -LiteralPath $dir) {
        if ((Get-Item -LiteralPath $dir).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected path' }
        foreach ($file in 'preflight.ps1','Run.cmd','request.zip','response.json','installed.json','unpacked.json','ui.xml') {
            [IO.File]::Delete((Join-Path $dir $file))
        }
        if ($env:GITHUB_JOB -cne 'build-windows') { [IO.Directory]::Delete($dir,$false) }
    }
    if ($env:GITHUB_JOB -cne 'build-windows' -and (Test-Path -LiteralPath $dir)) { throw 'Temporary packet remains' }
    if ($env:GITHUB_JOB -ceq 'build-windows') {
        foreach ($file in 'preflight.ps1','Run.cmd','request.zip','response.json','installed.json','unpacked.json','ui.xml') {
            if (Test-Path -LiteralPath (Join-Path $dir $file)) { throw 'Temporary packet remains' }
        }
    }
    if ($env:GITHUB_JOB -ceq 'build-windows') { Write-Output '::notice::Verified handoff packet removed' }
    elseif ($installed) { Write-Output '::notice::Verified handoff directory absent' }
    else { Write-Output '::notice::Verified temporary scheduled task and handoff directory absent' }
    return
}

Trace-Handoff 'session'
. "$PSScriptRoot\identity.ps1"
Trace-Handoff 'packet-access'
if ((Get-Item -LiteralPath $dir).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Unexpected handoff path' }
if ($env:GITHUB_JOB -cne 'build-windows') {
    $rules = (Get-Acl -LiteralPath $dir).GetAccessRules($true,$false,[Security.Principal.SecurityIdentifier])
    if (!($rules | Where-Object { $_.IdentityReference.Value -eq $ui.Value })) { throw 'Desktop identity changed since submission' }
}
Trace-Handoff 'packet-digests'
if ($Preflight) {
    if ((Get-FileHash -LiteralPath "$dir\preflight.ps1").Hash -cne $env:LAUNCHER_SHA) { throw 'Probe changed' }
} elseif ((Get-FileHash -LiteralPath "$dir\request.zip").Hash -cne $env:PACKET_SHA -or
    (Get-FileHash -LiteralPath "$dir\Run.cmd").Hash -cne $env:LAUNCHER_SHA) { throw 'Desktop input digest mismatch' }
if ($installed) {
    if ($Preflight) { throw 'Unexpected CI-01 desktop mode' }
    . "$PSScriptRoot/endpoint.ps1"
    Trace-Handoff 'endpoint-check'
    $endpoint = Get-DesktopEndpoint $folder $ui.Value
    if ($env:GITHUB_JOB -ceq 'build-windows') {
        . "$PSScriptRoot/release-task.ps1"
        $endpoint = New-ReleaseTask $endpoint $folder
    }
    Trace-Handoff 'endpoint-request'
    Invoke-DesktopEndpoint $endpoint $folder
    Trace-Handoff 'receipt'
    & "$PSScriptRoot/receive.ps1"
    return
}
Trace-Handoff 'task-definition'
$definition = $scheduler.NewTask(0)
$definition.RegistrationInfo.Description = $owner
$definition.Principal.UserId = $ui.Value
$definition.Principal.LogonType = 3 # TASK_LOGON_INTERACTIVE_TOKEN
$definition.Principal.RunLevel = 0 # TASK_RUNLEVEL_LUA
$definition.Settings.ExecutionTimeLimit = 'PT22M'
$definition.Settings.DisallowStartIfOnBatteries = $false
$definition.Settings.StopIfGoingOnBatteries = $false
$definition.Settings.AllowDemandStart = $true
$action = $definition.Actions.Create(0)
$action.Path = "$env:SystemRoot\System32\cmd.exe"
$action.WorkingDirectory = $dir
$action.Arguments = '/d /c .\Run.cmd'
if ($Preflight) {
    $action.Path = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
    $action.Arguments = '-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File ".\preflight.ps1"'
    $definition.Settings.ExecutionTimeLimit = 'PT3M'
}
# TASK_CREATE only, no triggers, password, persistent agent or elevation.
Trace-Handoff 'register'
$task = $folder.RegisterTaskDefinition($name,$definition,2,$ui.Value,$null,3)
try {
    Trace-Handoff 'registered-policy'
    if ($task.Definition.Principal.LogonType -ne 3 -or $task.Definition.Principal.RunLevel -ne 0 -or
        $task.Definition.Triggers.Count -ne 0) { throw 'Unexpected registered task configuration' }
    $deadline = [DateTime]::UtcNow.AddMinutes(23)
    Trace-Handoff 'start'
    $instance = $task.RunEx($null,4,1,$null) # TASK_RUN_USE_SESSION_ID
    if (!$instance) { throw 'No interactive task instance' }
    Write-Output '::notice::Started limited, interactive, demand-only Worker in Session 1'
    Trace-Handoff 'wait'
    do {
        Start-Sleep -Seconds 3
        $current = $folder.GetTask($name)
        if ([DateTime]::UtcNow -ge $deadline) { throw 'Desktop execution timed out' }
    } while ($current.State -in 2,4 -or $current.LastTaskResult -in 267009,267011)
    Trace-Handoff 'result'
    if ($current.LastTaskResult -ne 0) {
        $stage = 'launcher'
        $replyFile = Get-Item -LiteralPath "$dir\response.json"
        if ($replyFile.Length -gt 0 -and $replyFile.Length -le 8192 -and !($replyFile.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            if ($Preflight) {
                $phase = [IO.File]::ReadAllText($replyFile.FullName)
                if ($phase -cin 'session','d3d12','chrome','no-browser','launch','browser','webgl2','cleanup') { $stage = $phase }
            } else {
                $failure = (Get-Content -LiteralPath "$dir\response.json" -Raw | ConvertFrom-Json).failedStep
                if ($failure -cin 'desktop-test','installed','package','unpacked') { $stage = $failure }
            }
        }
        Write-Output "::error::Desktop Worker failed at $stage with exit $($current.LastTaskResult)"
        throw "Desktop Worker failed at $stage with exit $($current.LastTaskResult)"
    }
    if ($Preflight) {
        $file = Get-Item -LiteralPath "$dir\response.json"
        if ($file.Length -gt 64 -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            [IO.File]::ReadAllText($file.FullName) -cnotin 'D3D12+WebGL2+Chrome','D3D12+WebGL2+Edge') { throw 'Missing GPU receipt' }
        $browser = [IO.File]::ReadAllText($file.FullName).Split('+')[-1]
        Write-Output "::notice::Session 1 $browser D3D12 device and hardware WebGL2 pixel readback passed at $env:GITHUB_SHA (preflight only)"
    } else {
        Trace-Handoff 'receipt'
        & "$PSScriptRoot\receive.ps1"
    }
} finally {
    Trace-Handoff 'remove-task'
    Remove-AxiomTask
    Write-Output '::notice::Removed temporary desktop scheduled task'
}
