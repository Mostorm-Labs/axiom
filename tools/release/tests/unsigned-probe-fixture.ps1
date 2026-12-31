$ErrorActionPreference='Stop'
$probe = [IO.File]::ReadAllText((Resolve-Path .github/desktop/unsigned-probe.ps1))
. ([scriptblock]::Create($probe.Substring(0,$probe.IndexOf('$state = @{Stage=')))) @{}
$env:ProgramData=[IO.Path]::GetTempPath()
. ./.github/desktop/endpoint.ps1
$temp = Join-Path $env:ProgramData ([guid]::NewGuid().ToString('N'))
$null = [IO.Directory]::CreateDirectory($temp)
try {
  $env:AXIOM_WINDOWS_RUN_ROOT=$temp
  $env:GITHUB_RUN_ID='42';$env:GITHUB_SHA='a'*40
  $env:PACKET_SHA='B'*64;$env:LAUNCHER_SHA='C'*64;$env:PACKET_ID='a'*32
  $ticketPath=Join-Path $temp 'ticket'
  $file=Join-Path $temp 'response.json'
  function Start-Sleep($Seconds) {}
  $task=[pscustomobject]@{Count=0}
  $task | Add-Member ScriptMethod RunEx {
    $this.Count++
    if ($case -eq 'rejected') { throw 'rejected' }
    $run=if($case -eq 'wrong'){'41'}else{'42'}
    $step=if($case -eq 'compiler'){'compiler'}else{'complete'}
    if($case -eq 'array'){ $step=@('complete') }
    if($case -ne 'empty'){[IO.File]::WriteAllText($file,(@{run=$run;sha=$env:GITHUB_SHA;packet=$env:PACKET_SHA;stage=$step}|ConvertTo-Json))}
    return [pscustomobject]@{EnginePID=0}
  }
  $folder = [pscustomobject]@{}
  $folder | Add-Member ScriptMethod GetTask {
    $t=[pscustomobject]@{State=3;LastTaskResult=[int]($case -in 'empty','compiler')}
    $t|Add-Member ScriptMethod GetInstances {param($n) @{Count=0}}
    return $t
  }
  foreach($case in 'ok','empty','compiler','wrong','array','rejected') {
    [IO.File]::WriteAllText($file,'')
    $state=@{Stage='launch';Result='none'}
    $passed=$false
    try {Invoke-Probe $task $folder $state; $passed=$true} catch { if($case -eq 'ok'){throw} }
    if($passed -ne ($case -eq 'ok') -or (Test-Path $ticketPath)) { throw 'fixture failed' }
    if($case -eq 'compiler' -and $state.Stage -ne 'compiler') {throw 'lost stage'}
    if($case -eq 'rejected' -and ($state.Stage -ne 'launch' -or $state.Result -ne 'none')) { throw 'incorrect invocation report' }
    if($case -in 'wrong','array' -and ($state.Stage -ne 'task' -or $state.Result -ne 'zero')) { throw 'incorrect response report' }
    Write-Output "$case $($state.Stage) $($state.Result)"
  }
  if($task.Count -ne 6){throw 'duplicate'}
  $labels = 'zero','unknown','cleanup','arguments','session','installation','ticket-read','ticket-check',
            'paths','stale-response','digest','template','zip','batch','directory','command-start','command-return','unknown'
  $codes = @(0,1,9) + @(10..23) + @(999)
  foreach ($i in 0..($codes.Count-1)) {
    if ((Get-EntryOutcome $codes[$i]) -cne $labels[$i]) { throw 'exit classification' }
  }
  if ((Read-ProbeStage $file) -cne 'empty') { throw 'empty' }
  [IO.File]::WriteAllText($file,'{')
  if ((Read-ProbeStage $file) -cne 'format') { throw 'format' }
  [IO.File]::WriteAllText($file,'x'*513)
  if ((Read-ProbeStage $file) -cne 'oversize') { throw 'oversize' }
  if ((Read-ProbeStage $temp) -cne 'unsafe' -or (Read-ProbeStage $ticketPath) -cne 'unreadable') { throw 'path' }
  & {
    $proc = [pscustomobject]@{Name='powershell.exe';SessionId=1;ProcessId=42;CreationDate=(Get-Date)}
    function Invoke-CimMethod { if ($case -eq 'denied') { throw 'private' }; @{ReturnValue=0;Sid=$case} }
    function Get-CimInstance {
      if ($case -eq 'gone') { return $null }
      $copy = $proc.PSObject.Copy()
      if ($case -eq 'recycled') { $copy.CreationDate=$proc.CreationDate.AddSeconds(1) }
      return $copy
    }
    foreach ($case in 'same','different','denied','gone','recycled') {
      $expected = if ($case -in 'same','different') { $case } else { 'unknown' }
      if ((Get-ProbeOwner $proc 'same') -cne $expected) { throw 'owner' }
    }
  }
  Write-Output 'entry classifications passed'

  # A successful HTTP response is not a valid runtime. Reject it before extraction.
  . ./.github/desktop/fixture-python.ps1
  if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    function Assert-FixtureDirectory($Root,$Create,$Phase) { $null=[IO.Directory]::CreateDirectory($Root) }
  }
  [IO.File]::WriteAllText((Join-Path $temp 'py.zip'),'<html>redirect</html>')
  $phase='start'
  $rejected=$false
  try { New-FixturePython $temp EXE ([ref]$phase) } catch { $rejected=$true }
  if (!$rejected -or $phase -cne 'python-hash' -or (Test-Path "$temp/EXE/tools")) { throw 'archive accepted' }
  Write-Output 'runtime_fixture=bad-hash-rejected'
} finally {Remove-Item -LiteralPath $temp -Force -Recurse}
