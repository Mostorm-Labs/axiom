$ErrorActionPreference = 'Stop'
$env:ProgramData = [IO.Path]::GetTempPath()
. "$PSScriptRoot/endpoint.ps1"
. "$PSScriptRoot/provision.ps1"
function Reject([scriptblock]$action) {
    try { & $action } catch { return }
    throw 'Invalid deployment accepted'
}
foreach ($file in 'deploy','provision','desktop-entry','recover','endpoint') {
    $null = [scriptblock]::Create([IO.File]::ReadAllText("$PSScriptRoot/$file.ps1"))
}
if ((Get-InstallPlan 0 0 0 0) -ne 'create' -or (Get-InstallPlan 1 1 1 0) -ne 'verify') { throw 'Plan' }
Reject { Get-InstallPlan 1 1 0 0 }
Reject { Get-InstallPlan 1 1 1 1 }
Reject { Get-InstallPlan 0 1 1 0 }
Reject { Get-InstallPlan 1 0 1 0 }
function Start-Sleep($Seconds) {}
$ticketPath = Join-Path $env:ProgramData ([guid]::NewGuid().ToString('N'))
$mock = [pscustomobject]@{State=3;LastTaskResult=0;Stopped=$false}
$mock | Add-Member ScriptMethod GetTask { $this }
$mock | Add-Member ScriptMethod GetInstances { @{Count=0} }
$mock | Add-Member ScriptMethod Stop {
    if ($case -ne 'stuck') { $this.State=3 }
    $this.Stopped=$true
}
$mock | Add-Member ScriptMethod RunEx {
    if ($case -eq 'denied') { throw [UnauthorizedAccessException]::new() }
    $read = [IO.File]::Open($ticketPath,'Open','Read','ReadWrite,Delete')
    try { $probe = [IO.StreamReader]::new($read).ReadToEnd() } finally { $read.Dispose() }
    if ($probe -cnotmatch '^(check|stop)-([1-9][0-9]{5})$') { throw 'Probe' }
    $this.LastTaskResult = if ($case -eq 'wrong') { 0 } else { [int]$Matches[2] }
    $this.State = if ($case -in 'stop','timeout','stuck') { 4 } else { 3 }
    return $this
}
foreach ($case in 'check','stop','denied','wrong','timeout','stuck') {
    $mock.Stopped = $false
    if ($case -in 'check','stop') { Confirm-AxiomEndpoint $mock $mock ($case -eq 'stop') }
    else { Reject { Confirm-AxiomEndpoint $mock $mock ($case -eq 'stuck') } }
    if ((Test-Path $ticketPath) -or ($mock.Stopped -ne ($case -in 'stop','wrong','timeout','stuck'))) { throw "Cleanup $case" }
}

# Recovery never stops a different instance and waits for ready state.
$recordDir = Join-Path $env:ProgramData ([guid]::NewGuid().ToString('N'))
$null = [IO.Directory]::CreateDirectory($recordDir)
$identityFile = Join-Path $recordDir 'instance.txt'
try {
    $case = 'stop'
    $mock.Stopped = $false
    $mock.State = 4
    $mock | Add-Member NoteProperty InstanceGuid ([guid]::NewGuid())
    $collection = [pscustomobject]@{Count=1;Instance=$mock}
    $collection | Add-Member ScriptMethod Item { $this.Instance }
    $mock | Add-Member -Force ScriptMethod GetInstances {
        if ($this.State -eq 4) { return $collection }
        return @{Count=0}
    }
    [IO.File]::WriteAllText($identityFile,[guid]::NewGuid().ToString())
    Reject { Stop-RecordedInstance $mock $recordDir }
    if ($mock.Stopped) { throw 'Stopped another instance' }
    [IO.File]::WriteAllText($identityFile,$mock.InstanceGuid.ToString())
    Stop-RecordedInstance $mock $recordDir
    if (!$mock.Stopped) { throw 'Own instance still running' }
} finally {
    [IO.File]::Delete($identityFile)
    [IO.Directory]::Delete($recordDir)
}

# A scheduler read failure and a denied registration used to look identical.
$endpointRoot = Join-Path $env:ProgramData ([guid]::NewGuid().ToString('N'))
$unavailable = [pscustomobject]@{}
$unavailable | Add-Member ScriptMethod GetTask { throw [UnauthorizedAccessException]::new('private sentinel') }
try {
    Install-AxiomEndpoint $null $unavailable 'fixture' 'fixture'
    throw 'Unexpected success'
} catch {
    if ((Get-InstallDiagnostic $_.Exception) -cne 'task-query access-denied rollback=not-entered') {
        throw 'Query failure misclassified'
    }
}
$script:installStep = 'task-register'
$script:installFailure = "$script:installStep $(Get-InstallReason ([UnauthorizedAccessException]::new('private sentinel')))"
foreach ($state in 'removed','task','files') {
    $script:rollbackState = $state
    $expected = if ($state -eq 'removed') { 'removed' } else { "$state-failed io-error" }
    $detail = Get-InstallDiagnostic ([IO.IOException]::new('private sentinel'))
    if ($detail -cne "task-register access-denied rollback=$expected") { throw 'Rollback masked failure' }
}
if ((Get-InstallReason ([Exception]::new('private sentinel'))) -cne 'unavailable') { throw 'Unredacted failure' }

# Same construction path as the hosted COM check, using inert objects here.
$actions = [pscustomobject]@{Count=1;Fixed=@{Type=0}}
$actions | Add-Member ScriptMethod Create { $this.Fixed }
$actions | Add-Member ScriptMethod Item { $this.Fixed }
$factory = [pscustomobject]@{Collection=$actions}
$factory | Add-Member ScriptMethod NewTask {
    @{Actions=$this.Collection;RegistrationInfo=@{};Principal=@{};Settings=@{RestartCount=0};Triggers=@()}
}
$built = New-EndpointDefinition $factory 'S-1-5-21-1-2-3-1000'
Assert-TaskPolicy $built 'S-1-5-21-1-2-3-1000'
$built.Settings.MultipleInstances = 0
Reject { Assert-TaskPolicy $built 'S-1-5-21-1-2-3-1000' }
if ((Get-EndpointSecurity 'fixture') -cne 'D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;fixture)') { throw 'Descriptor' }
$null = [scriptblock]::Create([IO.File]::ReadAllText("$PSScriptRoot/test-task-definition.ps1"))
