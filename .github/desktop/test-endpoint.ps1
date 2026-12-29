# No real scheduler, account or installation.
$ErrorActionPreference = 'Stop'
$env:ProgramData = [IO.Path]::GetTempPath()
. "$PSScriptRoot/endpoint.ps1"
function Reject([scriptblock]$action) {
    try { & $action } catch { return }
    throw 'Invalid handoff accepted'
}
$env:PACKET_ID = 'a'*32
$env:GITHUB_RUN_ID = '123'
$env:GITHUB_SHA = 'b'*40
$env:PACKET_SHA = 'A'*64
$env:LAUNCHER_SHA = 'B'*64
$text = ($env:PACKET_ID,'123',$env:GITHUB_SHA,$env:PACKET_SHA,$env:LAUNCHER_SHA,1900000000) -join ':'
$ticket = Read-DesktopTicket $text 1899999999
Reject { Read-DesktopTicket $text 1900000000 }
Reject { Read-DesktopTicket $text 1800000000 }
Reject { Read-DesktopTicket ($text+';cmd') 1899999999 }
$request = @{run='123';parent='123';revision=$env:GITHUB_SHA;workflow=$env:GITHUB_SHA;attempt='1';visual=$true}
Assert-DesktopRequest $ticket $request
foreach ($key in $request.Keys) {
    $bad = $request.Clone()
    $bad[$key] = 'other'
    Reject { Assert-DesktopRequest $ticket $bad }
}
$instanceMock = [pscustomobject]@{Stopped=$false}
$instanceMock | Add-Member ScriptMethod Stop { $this.Stopped=$true }
$task = [pscustomobject]@{}
$task | Add-Member ScriptMethod RunEx {
    if ($case -eq 'denied') { throw [UnauthorizedAccessException]::new() }
    $inputStream = [IO.File]::Open($ticketPath,'Open','Read','ReadWrite,Delete')
    try {
        $active = Read-DesktopTicket ([IO.StreamReader]::new($inputStream).ReadToEnd()) ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds())
        Assert-DesktopRequest $active $request
    } finally { $inputStream.Dispose() }
    return $instanceMock
}
$folder = [pscustomobject]@{}
$folder | Add-Member ScriptMethod GetTask {
    $current = [pscustomobject]@{State=3;LastTaskResult=[int]($case -eq 'failure')}
    $current | Add-Member ScriptMethod GetInstances { @{Count=0} }
    $current
}
function Start-Sleep($Seconds) {}
$ticketPath = Join-Path $env:ProgramData ([guid]::NewGuid().ToString('N'))
$case = 'success'
Invoke-DesktopEndpoint $task $folder
if (Test-Path $ticketPath) { throw 'Lease not cleaned' }
foreach ($case in 'denied','failure') {
    Reject { Invoke-DesktopEndpoint $task $folder }
    if (Test-Path $ticketPath) { throw 'Failed lease not cleaned' }
}
$expired = (Get-Command Invoke-DesktopEndpoint).Definition.Replace('AddMinutes(23)','AddMinutes(-1)')
$case = 'timeout'
Reject { & ([scriptblock]::Create($expired)) $task $folder }
if (!$instanceMock.Stopped -or (Test-Path $ticketPath)) { throw 'Timeout cleanup failed' }
[IO.File]::WriteAllText($ticketPath,'busy')
try {
    Reject { Invoke-DesktopEndpoint $task $folder }
    if ([IO.File]::ReadAllText($ticketPath) -ne 'busy') { throw 'Foreign ticket modified' }
} finally { [IO.File]::Delete($ticketPath) }
$actions = [pscustomobject]@{Count=1;Fixed=@{
    Type=0;Path="$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
    Arguments=('-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "'+$endpointRoot+'\desktop-entry.ps1"')
    WorkingDirectory=$endpointRoot
}}
$actions | Add-Member ScriptMethod Item { $this.Fixed }
$definition = @{Actions=$actions;Triggers=@();Principal=@{UserId='S-1-5-21-1-2-3-1000';LogonType=3;RunLevel=0}
    Settings=@{AllowDemandStart=$true;MultipleInstances=2;ExecutionTimeLimit='PT22M';RestartCount=0}}
Assert-TaskPolicy $definition 'S-1-5-21-1-2-3-1000'
Reject { Assert-TaskPolicy $definition 'S-1-5-21-1-2-3-1001' }
$definition.Principal.RunLevel=1
Reject { Assert-TaskPolicy $definition 'S-1-5-21-1-2-3-1000' }
$definition.Principal.RunLevel=0
$actions.Fixed.Arguments += ' extra'
Reject { Assert-TaskPolicy $definition 'S-1-5-21-1-2-3-1000' }
$actions.Fixed.Arguments = $endpointArguments
$actions | Add-Member -Force ScriptMethod Item { throw 'synthetic read failure' }
Reject { Assert-TaskPolicy $definition 'S-1-5-21-1-2-3-1000' }

$env:COMPUTERNAME = 'fixture'
$target = 'S-1-5-21-1-2-3-1000'
function Resolve-EndpointAccount($name) {
    switch ($name) {
        'fixture\limited' { return $target }
        'limited' { return $target }
        'fixture\collision' { return $target }
        'collision' { return 'S-1-5-21-1-2-3-1001' }
        'fixture\multiple' { return $target,$target }
        default { throw 'private sentinel' }
    }
}
$actions | Add-Member -Force ScriptMethod Item { $this.Fixed }
foreach ($name in 'limited','fixture\limited') {
    $definition.Principal.UserId = $name
    Assert-TaskPolicy $definition $target
}
foreach ($name in $null,'',' ','collision','fixture\multiple','unknown','S-1-5-21-1-2-3-1001',42,@($target,$target)) {
    $definition.Principal.UserId = $name
    Reject { Assert-TaskPolicy $definition $target }
}
$broken = [pscustomobject]@{}
$broken | Add-Member ScriptProperty UserId { throw 'private sentinel' }
$definition.Principal = $broken
Reject { Assert-TaskPolicy $definition $target }

# Same installed endpoint and ticket in both modes. A failed service record
# must stop the instance even before RunEx returns to the endpoint.
. "$PSScriptRoot/release-task.ps1"
$instanceMock | Add-Member NoteProperty InstanceGuid ([guid]::NewGuid())
$originalJob = $env:GITHUB_JOB
$originalEvidence = $env:EVIDENCE
$env:EVIDENCE = (New-Item -ItemType Directory (Join-Path $env:ProgramData ([guid]::NewGuid().ToString()))).FullName
$case = 'success'
try {
    foreach ($job in 'rehearse','build-windows') {
        $env:GITHUB_JOB = $job
        $record = Join-Path $env:EVIDENCE 'instance.txt'
        $instanceMock.Stopped = $false
        $caller = if ($job -eq 'rehearse') { $task } else { New-ReleaseTask $task $folder }
        Invoke-DesktopEndpoint $caller $folder
        if ([IO.File]::ReadAllText($record) -cne $instanceMock.InstanceGuid.ToString() -or
            $instanceMock.Stopped -or (Test-Path $ticketPath)) { throw 'Instance tracking failed' }
        if ($job -eq 'build-windows') {
            Reject { Invoke-DesktopEndpoint $caller $folder }
            if (!$instanceMock.Stopped -or (Test-Path $ticketPath)) { throw 'Record failure leaked instance' }
        }
        [IO.File]::Delete($record)
    }
} finally {
    [IO.Directory]::Delete($env:EVIDENCE,$true)
    $env:GITHUB_JOB = $originalJob
    $env:EVIDENCE = $originalEvidence
}
