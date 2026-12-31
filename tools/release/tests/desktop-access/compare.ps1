# Synthetic inputs only. Never read or dispatch an installed task.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
if ($env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or $env:RUNNER_OS -cne 'Windows' -or
    $env:GITHUB_JOB -cne 'desktop-consumption' -or $env:GITHUB_EVENT_NAME -cne 'pull_request') {
    throw 'Hosted fixture only'
}
$desktop = (Resolve-Path '.github/desktop').Path
. "$desktop/workspace-access.ps1"
$root = Join-Path $env:ProgramData ('AxiomFixture-' + [guid]::NewGuid().ToString('N'))
$name = 'ax' + [guid]::NewGuid().ToString('N').Substring(0,13)
$created = $false
$owned = $false
$passed = $false
$phase = 'account'
$stages = @{10='principal';11='ticket';12='root';13='packet-path';14='digest';15='template';
    16='request';17='enter';18='command';19='copy';20='report';21='private';22='unexpected'}
try {
    $password = [Security.SecureString]::new()
    $buffer = [byte[]]::new(30)
    $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    try {
        $rng.GetBytes($buffer)
        foreach ($c in ('aA0!' + [Convert]::ToBase64String($buffer)).ToCharArray()) { $password.AppendChar($c) }
    } finally { $rng.Dispose(); [Array]::Clear($buffer,0,$buffer.Length) }
    $password.MakeReadOnly()
    $account = New-LocalUser -Name $name -Password $password -AccountExpires (Get-Date).AddHours(1)
    $created = $true
    $ui = $account.SID
    $service = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $users = Get-LocalGroup -SID 'S-1-5-32-545'
    if (!(Get-LocalGroupMember -Group $users | Where-Object { $_.SID -eq $ui })) {
        Add-LocalGroupMember -Group $users -Member $account
    }
    $phase = 'isolation'
    if (Test-Path -LiteralPath $root) { throw 'collision' }
    $base = [Security.AccessControl.DirectorySecurity]::new()
    $base.SetAccessRuleProtection($true,$false)
    $base.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $service,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
    $public = [Security.AccessControl.FileSystemAccessRule]::new(
        $ui,'ReadAndExecute','ContainerInherit,ObjectInherit','None','Allow')
    $base.AddAccessRule($public)
    $null = [IO.Directory]::CreateDirectory($root,$base)
    $owned = $true
    $install = Join-Path $root 'AxiomDesktopV1'
    $null = [IO.Directory]::CreateDirectory("$install\inbox")
    foreach ($file in 'endpoint.ps1','Run-Axiom-SDK.cmd.in') {
        [IO.File]::Copy("$desktop\$file","$install\$file")
    }
    $scratch = Join-Path $root 'scratch'
    $base.SetAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $ui,'Modify','ContainerInherit,ObjectInherit','None','Allow'))
    $null = [IO.Directory]::CreateDirectory($scratch,$base)
    $phase = 'entry-fixture'
    # Retain the installed entry's actual ticket, path, digest, template and ZIP
    # checks. The hosted VM has no interactive endpoint. Stop before the app.
    $entry = [IO.File]::ReadAllText("$desktop\desktop-entry.ps1")
    $start = $entry.IndexOf('    Assert-EndpointPath $endpointRoot')
    $stop = $entry.IndexOf('    try {', $entry.IndexOf('    Push-Location -LiteralPath $dir'))
    if ($start -lt 0 -or $stop -le $start) { throw 'unexpected consumer' }
    $checks = $entry.Substring($start,$stop-$start)
    foreach ($point in @(@('Assert-EndpointPath $dir $true',12),@("foreach (`$file in 'request.zip'",13),
                         @('if ((Get-Item -LiteralPath',14),@('$template = ',15),@('Add-Type -AssemblyName',16),
                         @('Push-Location -LiteralPath',17))) {
        if (!$checks.Contains($point[0])) { throw 'missing check' }
        $checks = $checks.Replace($point[0],('$phase = '+$point[1]+"`n    "+$point[0]))
    }
    $consumer = [IO.File]::ReadAllText("$PSScriptRoot/desktop-consumer.ps1").Replace('# PACKET_CHECKS',$checks)
    [IO.File]::WriteAllText("$install\consume.ps1",$consumer)
    $payload = Join-Path $root 'source'
    $null = [IO.Directory]::CreateDirectory($payload)
    $revision = 'a'*40
    $request = @{run='42';parent='42';workflow=$revision;revision=$revision;attempt='1';visual=$true}
    [IO.File]::WriteAllText("$payload\request.json",($request | ConvertTo-Json -Compress))
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $all = $true
    foreach ($case in 'current','legacy') {
        $phase = 'directory'
        $id = [guid]::NewGuid().ToString('N')
        $packet = Join-Path $root "AxiomUI-$id"
        $base.RemoveAccessRuleAll($public)
        if ($case -ceq 'legacy') { $base.AddAccessRule($public) }
        $null = [IO.Directory]::CreateDirectory($packet,$base)
        if ($case -ceq 'current') {
            [IO.File]::WriteAllText("$packet\private.fixture",'private')
            Grant-AxiomWorkspaceTraversal $packet $ui
        }
        $phase = 'packet'
        [IO.Compression.ZipFile]::CreateFromDirectory($payload,"$packet\request.zip")
        $hash = (Get-FileHash -LiteralPath "$packet\request.zip").Hash
        Push-Location -LiteralPath $packet
        try {
            & python -I -B "$desktop/make_worker.py" 42 $id $hash *> $null
            if ($LASTEXITCODE -ne 0) { throw 'launcher' }
        } finally { Pop-Location }
        $launcher = (Get-FileHash -LiteralPath "$packet\Run.cmd").Hash
        [IO.File]::WriteAllText("$packet\probe.cmd","@exit /b 37`r`n")
        foreach ($file in 'request.zip','Run.cmd','probe.cmd') {
            if ($case -ceq 'current') { Grant-AxiomPacketFile "$packet\$file" 'ReadAndExecute' $service $ui }
        }
        foreach ($file in 'response.json','installed.json','unpacked.json','ui.xml') {
            [IO.File]::WriteAllText("$packet\$file",'')
            Grant-AxiomPacketFile "$packet\$file" 'ReadAndExecute,Write' $service $ui
        }
        $phase = 'ticket'
        $expires = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 120
        $body = ($id,'42',$revision,$hash,$launcher,$expires) -join ':'
        $lease = [IO.FileStream]::new("$install\inbox\active.txt",[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,
            [IO.FileShare]::Read,4096,[IO.FileOptions]::DeleteOnClose)
        $child = $null
        try {
            $data = [Text.Encoding]::ASCII.GetBytes($body)
            $lease.Write($data,0,$data.Length)
            $lease.Flush()
            $phase = 'start'
            $info = [Diagnostics.ProcessStartInfo]::new()
            $info.FileName = "$PSHOME\powershell.exe"
            $info.WorkingDirectory = $install
            $info.Arguments = '-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File .\consume.ps1 ' + $case
            $info.UseShellExecute = $false
            $info.CreateNoWindow = $true
            $info.UserName = $account.Name
            $info.Domain = $env:COMPUTERNAME
            $info.Password = $password
            $info.LoadUserProfile = $false
            $info.RedirectStandardOutput = $true
            $info.RedirectStandardError = $true
            $info.EnvironmentVariables.Clear()
            foreach ($key in 'SystemRoot','windir','ComSpec','PATHEXT') {
                $info.EnvironmentVariables[$key] = [Environment]::GetEnvironmentVariable($key)
            }
            $info.EnvironmentVariables['PSModulePath'] = "$PSHOME\Modules"
            $info.EnvironmentVariables['Path'] = "$env:SystemRoot\System32;$PSHOME"
            $info.EnvironmentVariables['FIXTURE_ID'] = $ui.Value
            $info.EnvironmentVariables['ProgramData'] = $root
            $info.EnvironmentVariables['TEMP'] = $scratch
            $info.EnvironmentVariables['TMP'] = $scratch
            $child = [Diagnostics.Process]::Start($info)
            $null = $child.StandardOutput.ReadToEndAsync()
            $null = $child.StandardError.ReadToEndAsync()
            if (!$child.WaitForExit(60000)) { throw 'timeout' }
            $code = $child.ExitCode
            if ($code -eq 0) { $label = 'passed' }
            elseif ($stages.ContainsKey($code)) { $label = $stages[$code] }
            else { $label = 'launch-failed' }
            Write-Output "$case=$label"
            if ($code -ne 0 -or [IO.File]::ReadAllText("$packet\response.json") -cne 'ok') { $all=$false }
        } finally {
            $lease.Dispose()
            if ($child) {
                if (!$child.HasExited) { $child.Kill(); $child.WaitForExit() }
                $child.Dispose()
            }
        }
        $phase = 'ticket-close'
        if (Test-Path -LiteralPath "$install\inbox\active.txt") { throw 'lease remains' }
    }
    $passed = $all
} catch { Write-Output "fixture-failed=$phase" }
finally {
    if ($password) { $password.Dispose() }
    try {
        if ($created) {
            Remove-LocalUser -SID $account.SID
            if (Get-LocalUser | Where-Object { $_.SID -eq $account.SID }) { throw 'account remains' }
        }
        Write-Output 'account-cleanup=ok'
    } catch { $passed=$false; Write-Output 'account-cleanup=failed' }
    try {
        if ($owned) {
            Remove-Item -Recurse -Force -LiteralPath $root
            if (Test-Path -LiteralPath $root) { throw 'directory remains' }
        }
        Write-Output 'file-cleanup=ok'
    } catch { $passed=$false; Write-Output 'file-cleanup=failed' }
}
if (!$passed) { exit 1 }
exit 0
