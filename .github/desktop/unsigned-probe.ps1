# A single synthetic request. No registration, service changes, SDK or signing.
param([Parameter(Mandatory)][hashtable]$Receipt)
$Receipt.Entered = $true
[Console]::WriteLine('script=entered')
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$WarningPreference = 'SilentlyContinue'
function Get-ProbeOwner($entry,$expected) {
    # Observation only. A missing owner, denied query or recycled PID is inconclusive.
    try {
        if (!$expected -or !$entry.ProcessId -or !$entry.CreationDate -or
            $entry.SessionId -ne 1 -or $entry.Name -ine 'powershell.exe') { return 'unknown' }
        $owner = Invoke-CimMethod -InputObject $entry -MethodName GetOwnerSid -OperationTimeoutSec 2
        if ($owner.ReturnValue -ne 0 -or $owner.Sid -isnot [string] -or !$owner.Sid) { return 'unknown' }
        $again = Get-CimInstance Win32_Process -Filter "ProcessId=$($entry.ProcessId) AND SessionId=1" -Property Name,ProcessId,CreationDate,SessionId -OperationTimeoutSec 2
        if (!$again -or $again.ProcessId -ne $entry.ProcessId -or $again.SessionId -ne 1 -or
            $again.CreationDate -ne $entry.CreationDate -or $again.Name -ine $entry.Name) { return 'unknown' }
        if ($owner.Sid -ceq $expected) { return 'same' }
        return 'different'
    } catch { return 'unknown' }
}
function Get-EntryOutcome($code) {
    if ($null -eq $code) { return 'unknown' }
    if ($code -eq 0) { return 'zero' }
    if ($code -eq 9) { return 'cleanup' }
    $labels = 'arguments','session','installation','ticket-read','ticket-check','paths','stale-response',
              'digest','template','zip','batch','directory','command-start','command-return'
    if ($code -ge 10 -and $code -le 23) { return $labels[($code - 10)] }
    return 'unknown'
}
function Watch-Launcher($instance, $state, $since, $expected) {
    # Best effort only. Do not attribute unrelated desktop processes or read command lines.
    $engine = [int]$instance.EnginePID
    if ($engine -le 0) { return }
    $entry = Get-CimInstance Win32_Process -Filter "ProcessId=$engine AND SessionId=1" -Property Name,ProcessId,CreationDate,SessionId -OperationTimeoutSec 2
    if ($entry.ProcessId -ne $engine -or $entry.Name -ine 'powershell.exe' -or $entry.CreationDate -lt $since) { return }
    $state.Stage = 'entry'
    $state.Owner = Get-ProbeOwner $entry $expected
    $watch = $engine
    for ($i=0; $i -lt 60 -and $instance.State -eq 4; $i++) {
        $children = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$watch AND SessionId=1" -Property Name,ProcessId,CreationDate -OperationTimeoutSec 2)
        foreach ($item in $children) {
            if ($item.CreationDate -lt $since) { continue }
            if ($watch -eq $engine -and $item.Name -ieq 'cmd.exe') {
                $state.Stage = 'cmd'
                $watch = [int]$item.ProcessId
                break
            }
            if ($watch -eq $engine) { continue }
            if ($item.Name -ieq 'powershell.exe' -and $state.Stage -eq 'cmd') { $state.Stage = 'shell' }
            if ($item.Name -ieq 'vswhere.exe') { $state.Stage = 'vswhere' }
            if ($item.Name -ieq 'python.exe') { $state.Stage = 'python'; return }
        }
        Start-Sleep -Milliseconds 100
    }
}
function Read-ProbeStage($file) {
    try {
        $item = Get-Item -LiteralPath $file -Force -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { return 'unsafe' }
        if ($item.Length -eq 0) { return 'empty' }
        if ($item.Length -gt 512) { return 'oversize' }
        $text = [IO.File]::ReadAllText($file)
    } catch { return 'unreadable' }
    if (!$text.TrimStart().StartsWith('{')) { return 'format' }
    try { $r = $text | ConvertFrom-Json -ErrorAction Stop } catch { return 'format' }
    foreach ($field in 'stage','run','sha','packet') {
        if ($r.$field -isnot [string]) { return 'format' }
    }
    if ($r.run -cne $env:GITHUB_RUN_ID -or $r.sha -cne $env:GITHUB_SHA -or $r.packet -cne $env:PACKET_SHA) { return 'batch' }
    if ($r.stage -cnotmatch '\A(response|desktop|compiler|complete)\z') { return 'format' }
    return $r.stage
}
function Invoke-Probe($task, $folder, $state, $expected) {
    $state.Owner = 'unknown'
    $proxy = [pscustomobject]@{Endpoint=$task; Observation=$state; Expected=$expected}
    $proxy | Add-Member ScriptMethod RunEx {
        param($parameters,$flags,$session,$user)
        if ($null -ne $parameters -or $flags -ne 4 -or $session -ne 1 -or $null -ne $user) { throw 'Unexpected request' }
        $since = Get-Date
        [Console]::WriteLine('endpoint=calling')
        $instance = $this.Endpoint.RunEx($null,4,1,$null)
        if (!$instance) { throw 'Not started' }
        $this.Observation.Stage = 'task'
        [Console]::WriteLine('endpoint=started')
        try { Watch-Launcher $instance $this.Observation $since $this.Expected } catch {}
        return $instance
    }
    $returned = $false
    try {
        Invoke-DesktopEndpoint $proxy $folder
        $returned = $true
    } finally {
        # Record only fixed categories before cleanup. Never turn an observed exit into success.
        if ($state.Stage -ne 'launch') {
            [Console]::WriteLine("principal=$($state.Owner)")
            $last = $folder.GetTask($endpointName)
            if ($last.State -eq 3 -and $last.GetInstances(0).Count -eq 0 -and !(Test-Path -LiteralPath $ticketPath)) {
                $state.Result = Get-EntryOutcome $last.LastTaskResult
                $response = Read-ProbeStage (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'response.json')
                [Console]::WriteLine("response=$response")
                if ($response -cin 'response','desktop','compiler','complete') { $state.Stage = $response }
            }
        }
    }
    if (!$returned -or $state.Stage -ne 'complete' -or $state.Result -ne 'zero') { throw 'Probe incomplete' }
}

$state = @{Stage='context';Result='none'}
$created = 'no'
$cleanup = 'not-created'
$success = $false
try {
    if ($env:GITHUB_EVENT_NAME -cne 'workflow_dispatch' -or $env:GITHUB_REF -cne 'refs/heads/main' -or
        $env:GITHUB_WORKFLOW_REF -cne 'Mostorm-Labs/axiom/.github/workflows/ci01-desktop-probe.yml@refs/heads/main' -or
        $env:GITHUB_RUN_ATTEMPT -cne '1' -or $env:RUNNER_ENVIRONMENT -cne 'self-hosted' -or
        $env:RUNNER_NAME -cne 'windows-ci-01' -or $env:GITHUB_JOB -cne 'build-windows') { throw 'scope' }
    $state.Stage = 'session'
    . "$PSScriptRoot/compatibility.ps1"
    Initialize-AxiomConsole
    if (![AxiomConsole]::Ready()) { throw 'session' }
    $state.Stage = 'endpoint'
    . "$PSScriptRoot/identity.ps1"
    $state.Stage = 'workspace'
    $created = 'unknown'
    $cleanup = 'unconfirmed'
    & "$PSScriptRoot/windows-work-root.ps1" create
    $created = 'yes'
    [Console]::WriteLine('workspace=created')
    $line = [IO.File]::ReadAllText($env:GITHUB_ENV).Trim()
    if ($line -cnotmatch '^AXIOM_WINDOWS_RUN_ROOT=(.+\\AxiomUI-([a-f0-9]{32}))$') { throw 'workspace' }
    $root = $env:AXIOM_WINDOWS_RUN_ROOT = $Matches[1]
    $env:PACKET_ID = $Matches[2]
    if ([IO.Path]::GetDirectoryName($root) -ine $env:ProgramData) { throw 'workspace' }
    $tempBefore,$tmpBefore = $env:TEMP,$env:TMP
    $env:TEMP = $env:TMP = $root
    $phase = 'python-setup'
    try {
        . "$PSScriptRoot/fixture-python.ps1"
        $runtime = Join-Path $root 'runtime'
        Save-FixturePython $runtime ([ref]$phase)
        [Console]::WriteLine('runtime=downloaded hash=verified')
        $python = New-FixturePython $runtime 'EXE' ([ref]$phase)
        [Console]::WriteLine('runtime=extracted version=verified')
    } catch { $state.Stage = $phase; throw }
    $state.Stage = 'request'
    Push-Location -LiteralPath $root
    try {
        & $python -I -B "$PSScriptRoot\unsigned_probe.py"
        if ($LASTEXITCODE) { throw 'request' }
        $env:PACKET_SHA = (Get-FileHash -LiteralPath "$root\request.zip").Hash
        $state.Stage = 'launcher'
        & $python -I -B "$PSScriptRoot\make_worker.py" $env:GITHUB_RUN_ID $env:PACKET_ID $env:PACKET_SHA
        if ($LASTEXITCODE) { throw 'launcher' }
        $env:LAUNCHER_SHA = (Get-FileHash -LiteralPath "$root\Run.cmd").Hash
        [IO.File]::WriteAllText("$root\response.json",'')
    } finally { Pop-Location }
    [Console]::WriteLine('request=packed launcher=ready')
    $state.Stage = 'grant'
    . "$PSScriptRoot/workspace-access.ps1"
    Grant-AxiomWorkspaceTraversal $root $ui
    foreach ($file in 'request.zip','Run.cmd') { Grant-AxiomPacketFile "$root\$file" 'ReadAndExecute' $identity $ui }
    Grant-AxiomPacketFile "$root\response.json" 'ReadAndExecute,Write' $identity $ui
    $state.Stage = 'launch'
    if (![AxiomConsole]::Ready()) { $state.Stage = 'session'; throw 'session' }
    $task = Get-DesktopEndpoint $folder $ui.Value
    Invoke-Probe $task $folder $state $ui.Value
    $success = $true
} catch { $success = $false }
finally {
    if ($tempBefore) { $env:TEMP = $tempBefore; $env:TMP = $tmpBefore }
    if ($created -eq 'yes' -and !$env:AXIOM_EXIT_UNCONFIRMED) {
        try {
            if ($state.Stage -in 'task','entry','cmd','shell','vswhere','python','response','desktop','compiler','complete') {
                $final = $folder.GetTask($endpointName)
                if ($final.State -ne 3 -or $final.GetInstances(0).Count -ne 0 -or (Test-Path -LiteralPath $ticketPath)) { throw 'busy' }
            }
            & "$PSScriptRoot/windows-work-root.ps1" cleanup
            $cleanup = 'removed'
        } catch { $success = $false }
    }
}
[Console]::WriteLine("probe=$($state.Stage) result=$($state.Result)")
[Console]::WriteLine("created=$created cleanup=$cleanup")
if (!$success -or $cleanup -ne 'removed') { exit 1 }
$Receipt.Verified = $true
exit 0
