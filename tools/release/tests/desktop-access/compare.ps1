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
$ownedPackets = @()
# Only instrument disposable copies, never the original launcher.
function Write-Control($file,$mode) {
    $body = [IO.File]::ReadAllText($file)
    if ($mode -eq 'headless') {
        $guard = '$s -ne 1 -or ![Environment]::UserInteractive -or $a'
        if (!$body.Contains($guard)) { throw 'session guard changed' }
        $body = $body.Replace($guard,'$s -ne [int]$env:FIXTURE_SESSION -or $a')
    }
    $markers = [ordered]@{
        'if not exist "%AX_PACKET%"' = 'packet'
        'if not exist "%AX_VSWHERE%"' = 'vswhere-file'
        'mkdir "%AX_TEMP%"' = 'mkdir'
        'pushd "%AX_TEMP%"' = 'pushd'
        'if($s -ne ' = 'session'
        '[IO.File]::Copy(' = 'extract'
        '"%AX_VSWHERE%" -latest' = 'vswhere'
        'call "%AX_VS%' = 'vcvars'
        'cd /d "%AX_TEMP%' = 'payload'
        '"%CD%\py\python.exe"' = 'python'
    }
    $seen = @()
    $out = foreach ($line in ($body -split '\r?\n')) {
        foreach ($key in $markers.Keys) {
            if ($line.Contains($key)) {
                $seen += $key
                'echo TRACE/' + $markers[$key]
                if ($markers[$key] -eq 'python') {
                    'if "%VCToolsVersion:~0,6%"=="14.51." echo FIXTURE/toolset'
                }
            }
        }
        $line
    }
    if (($seen -join '|') -cne ($markers.Keys -join '|')) { throw 'template changed' }
    [IO.File]::WriteAllText($file,($out -join [Environment]::NewLine),[Text.Encoding]::ASCII)
}

function Invoke-Case($mode,$policy) {
    $script:phase = 'directory'
    $id = [guid]::NewGuid().ToString('N')
    $packet = Join-Path $env:ProgramData "AxiomUI-$id"
    if (Test-Path -LiteralPath $packet) { throw 'collision' }
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $service,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
    if ($policy -eq 'legacy') { $acl.AddAccessRule($public) }
    $null = [IO.Directory]::CreateDirectory($packet,$acl)
    $script:ownedPackets += $packet
    if ($policy -eq 'current') { Grant-AxiomWorkspaceTraversal $packet $ui }
    $script:phase = 'packet'
    [IO.File]::Copy("$source\request.zip","$packet\request.zip")
    Push-Location -LiteralPath $packet
    try {
        & $python -I -B "$desktop\make_worker.py" $env:GITHUB_RUN_ID $id $hash *> $null
        if ($LASTEXITCODE) { throw 'launcher' }
    } finally { Pop-Location }
    if ($mode -ne 'original') { Write-Control "$packet\Run.cmd" $mode }
    $launcher = (Get-FileHash -LiteralPath "$packet\Run.cmd").Hash
    [IO.File]::WriteAllText("$packet\response.json",'')
    if ($policy -eq 'current') {
        foreach ($file in 'request.zip','Run.cmd') {
            Grant-AxiomPacketFile "$packet\$file" 'ReadAndExecute' $service $ui
        }
    }
    Grant-AxiomPacketFile "$packet\response.json" 'ReadAndExecute,Write' $service $ui
    $script:phase = 'start'
    $child = $null
    try {
        $info = [Diagnostics.ProcessStartInfo]::new()
        $info.FileName = "$PSHOME\powershell.exe"
        $info.WorkingDirectory = $root
        $info.Arguments = '-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File "' + $root + '\consume.ps1"'
        $info.UseShellExecute = $false
        $info.CreateNoWindow = $true
        $info.UserName = $account.Name
        $info.Domain = $env:COMPUTERNAME
        $info.Password = $password
        $info.LoadUserProfile = $false
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $e = $info.EnvironmentVariables
        $e.Clear()
        foreach ($key in 'SystemRoot','windir','ComSpec','PATHEXT','OS','SystemDrive','ProgramData','ALLUSERSPROFILE',
            'ProgramFiles','ProgramFiles(x86)','ProgramW6432','CommonProgramFiles','CommonProgramFiles(x86)',
            'CommonProgramW6432','PROCESSOR_ARCHITECTURE','NUMBER_OF_PROCESSORS','COMPUTERNAME') {
            $e[$key] = [Environment]::GetEnvironmentVariable($key)
        }
        $e['PSModulePath'] = "$PSHOME\Modules"
        $e['Path'] = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem;$PSHOME"
        $e['FIXTURE_ID'] = $ui.Value
        $e['FIXTURE_PACKET'] = $id
        $e['FIXTURE_LAUNCHER'] = $launcher
        $e['FIXTURE_SHA'] = $hash
        $e['TEMP'] = $e['TMP'] = $scratch
        $e['USERPROFILE'] = $profileDir
        $e['LOCALAPPDATA'] = $e['APPDATA'] = $profileDir
        $e['VSCMD_SKIP_SENDTELEMETRY'] = '1'
        $child = [Diagnostics.Process]::Start($info)
        $stdout = $child.StandardOutput.ReadToEndAsync()
        $stderr = $child.StandardError.ReadToEndAsync()
        if (!$child.WaitForExit(90000)) { throw 'timeout' }
        $raw = $stdout.GetAwaiter().GetResult()
        $null = $stderr.GetAwaiter().GetResult()
        $code = $child.ExitCode
    } finally {
        if ($child) {
            if (!$child.HasExited) { $child.Kill(); $child.WaitForExit() }
            $child.Dispose()
        }
    }
    $script:phase = 'receipt'
    $result = switch ($code) {
        0 {'zero'} 1 {'one'} 9 {'cleanup'} 101 {'principal'} 102 {'digest'} 103 {'enter'}
        104 {'command'} 105 {'write'} default {'other'}
    }
    $stage = if ($raw.Contains('Request unavailable.')) {'unavailable'}
        elseif ($raw.Contains('Checking the SDK packet')) {'copy-or-later'}
        elseif ($raw.Contains('desktop only')) {'before-copy'} else {'no-banner'}
    foreach ($line in $raw -split '\r?\n') {
        if ($line -cmatch '^TRACE/(packet|vswhere-file|mkdir|pushd|session|extract|vswhere|vcvars|payload|python)$') {
            $stage=$Matches[1]
        }
    }
    $response='empty'
    if ((Get-Item -LiteralPath "$packet\response.json").Length) {
        $record=[IO.File]::ReadAllText("$packet\response.json") | ConvertFrom-Json
        if ($record.stage -isnot [string] -or $record.stage -cnotmatch '\A(response|desktop|compiler|complete)\z' -or
            $record.packet -cne $hash -or $record.run -cne $env:GITHUB_RUN_ID -or $record.sha -cne $env:GITHUB_SHA) { throw 'batch' }
        $response=$record.stage
    }
    $clean = @(Get-ChildItem -LiteralPath $scratch -Force).Count -eq 0
    $writable=$raw.Contains('FIXTURE/writable')
    $headless=$raw.Contains('FIXTURE/headless')
    $toolset=$raw.Contains('FIXTURE/toolset')
    Write-Host "case=$mode policy=$policy headless=$headless last=$stage result=$result toolset=$toolset response=$response writable=$writable temp-clean=$clean"
    if (!$clean -or !$writable -or $code -notin 0,1) { $script:passed=$false }
    if ($mode -eq 'headless' -and (!$toolset -or $stage -ne 'python' -or $response -notin 'desktop','complete')) {
        $script:passed=$false
    }
}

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
    [IO.File]::Copy("$PSScriptRoot\desktop-consumer.ps1","$root\consume.ps1")
    $scratch = Join-Path $root 'scratch'
    $profileDir = Join-Path $root 'profile'
    $base.SetAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $ui,'Modify','ContainerInherit,ObjectInherit','None','Allow'))
    $null = [IO.Directory]::CreateDirectory($scratch,$base)
    $null = [IO.Directory]::CreateDirectory($profileDir,$base)
    $phase = 'runtime'
    . "$desktop/fixture-python.ps1"
    $source = Join-Path $root 'source'
    Assert-FixtureDirectory $source $true ([ref]$phase)
    $runtime = Join-Path $source 'runtime'
    Save-FixturePython $runtime ([ref]$phase)
    $python = New-FixturePython $runtime EXE ([ref]$phase)
    $phase='synthetic-request'
    Push-Location -LiteralPath $source
    try {
        & $python -I -B "$desktop\unsigned_probe.py" *> $null
        if ($LASTEXITCODE) { throw 'request' }
    } finally { Pop-Location }
    $hash=(Get-FileHash -LiteralPath "$source\request.zip").Hash
    $passed=$true
    foreach ($mode in 'original','trace','headless') {
        foreach ($policy in 'current','legacy') {
            Invoke-Case $mode $policy
        }
    }
} catch { $passed=$false; Write-Output "fixture-failed=$phase" }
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
        foreach ($dir in $ownedPackets) {
            Remove-Item -Recurse -Force -LiteralPath $dir
            if (Test-Path -LiteralPath $dir) { throw 'packet remains' }
        }
        if ($owned) {
            Remove-Item -Recurse -Force -LiteralPath $root
            if (Test-Path -LiteralPath $root) { throw 'directory remains' }
        }
        Write-Output 'file-cleanup=ok'
    } catch { $passed=$false; Write-Output 'file-cleanup=failed' }
}
if (!$passed) { exit 1 }
exit 0
