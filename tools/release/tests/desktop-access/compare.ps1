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
$packetOwned = $false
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
                    '>fixture.cpp echo static_assert(_MSC_VER == 1951,"toolchain");'
                    'cl.exe /nologo /c fixture.cpp >nul 2>&1'
                    'if not errorlevel 1 echo FIXTURE/compiled'
                }
            }
        }
        $line
    }
    if (($seen -join '|') -cne ($markers.Keys -join '|')) { throw 'template changed' }
    [IO.File]::WriteAllText($file,($out -join [Environment]::NewLine),[Text.Encoding]::ASCII)
}

function Invoke-Case($mode,$policy) {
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
        $script:phase = 'wait'
        if (!$child.WaitForExit(300000)) { throw 'timeout' }
        $raw = $stdout.GetAwaiter().GetResult()
        $null = $stderr.GetAwaiter().GetResult()
        $code = $child.ExitCode
    } finally {
        if ($child) {
            if (!$child.HasExited) {
                # Terminate only the timed-out fixture tree, including cmd and its children.
                & "$env:SystemRoot\System32\taskkill.exe" /PID $child.Id /T /F *> $null
                if (!$child.WaitForExit(10000)) { throw 'fixture tree did not exit' }
            }
            $child.Dispose()
        }
    }
    $script:phase = 'receipt'
    $result = switch ($code) {
        0 {'zero'} 1 {'one'} 9 {'cleanup'} 101 {'principal'} 102 {'digest'} 103 {'enter'}
        104 {'command'} 105 {'write'} 106 {'isolation'} default {'other'}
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
    $compiled=$raw.Contains('FIXTURE/compiled')
    $isolated=$raw.Contains('FIXTURE/isolated')
    $lookupResult = if ($raw.Contains('FIXTURE/present')) { 'present' }
        elseif ($raw.Contains('FIXTURE/absent')) { 'absent' } else { 'unknown' }
    Write-Host "case=$mode policy=$policy lookup=$lookupResult headless=$headless last=$stage result=$result toolset=$toolset compiled=$compiled response=$response writable=$writable private-isolated=$isolated temp-clean=$clean"
    if (!$clean -or !$writable -or !$isolated -or $code -notin 0,1) { $script:passed=$false }
    if ($policy -eq 'before') {
        if ($lookupResult -ne 'absent' -or $stage -ne 'unavailable' -or $code -ne 1 -or $response -ne 'empty') { $script:passed=$false }
    } elseif ($lookupResult -ne 'present' -or $stage -in 'unavailable','no-banner','packet') { $script:passed=$false }
    if ($mode -eq 'headless' -and (!$toolset -or !$compiled -or $stage -ne 'python' -or $response -notin 'desktop','complete')) {
        $script:passed=$false
    }
}
function Remove-Fixture($dir) {
    foreach ($n in 1..8) {
        try {
            if (Test-Path -LiteralPath $dir) { Remove-Item -Recurse -Force -LiteralPath $dir }
            if (!(Test-Path -LiteralPath $dir)) { return 'ok' }
        } catch {}
        Start-Sleep -Seconds 2
    }
    return 'failed'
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
    $script:phase = 'directory'
    $id = [guid]::NewGuid().ToString('N')
    $packet = Join-Path $env:ProgramData "AxiomUI-$id"
    if (Test-Path -LiteralPath $packet) { throw 'collision' }
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $service,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
    $null = [IO.Directory]::CreateDirectory($packet,$acl)
    $packetOwned = $true
    [IO.File]::WriteAllText("$packet\private.fixture",'test')
    $null = [IO.Directory]::CreateDirectory("$packet\private")
    [IO.File]::WriteAllText("$packet\private\child.fixture",'test')
    # Baseline: identical to the pre-fix recipient grant.
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $ui,'ReadAttributes,Traverse','None','None','Allow'))
    [IO.Directory]::SetAccessControl($packet,$acl)
    [IO.File]::WriteAllText("$packet\private\later.fixture",'test')
    $script:phase = 'packet'
    [IO.File]::Copy("$source\request.zip","$packet\request.zip")
    Push-Location -LiteralPath $packet
    try {
        & $python -I -B "$desktop\make_worker.py" $env:GITHUB_RUN_ID $id $hash *> $null
        if ($LASTEXITCODE) { throw 'launcher' }
    } finally { Pop-Location }
    $launcher = (Get-FileHash -LiteralPath "$packet\Run.cmd").Hash
    $lookup = @('@echo off','if not exist "%AX_PACKET%" goto :unavailable',
        'echo FIXTURE/present','exit /b 0',':unavailable','echo FIXTURE/absent','exit /b 0')
    [IO.File]::WriteAllLines("$packet\lookup.cmd", [string[]]$lookup, [Text.Encoding]::ASCII)
    [IO.File]::WriteAllText("$packet\response.json",'')
    foreach ($file in 'request.zip','Run.cmd','lookup.cmd') {
        Grant-AxiomPacketFile "$packet\$file" 'ReadAndExecute' $service $ui
    }
    Grant-AxiomPacketFile "$packet\response.json" 'ReadAndExecute,Write' $service $ui
    $passed=$true
    Invoke-Case original before
    # Same account, files, working directory and command. Change only the root ACE.
    Grant-AxiomWorkspaceTraversal $packet $ui
    Invoke-Case original after
    # The hosted VM has no UI. Use a traced copy for the downstream toolchain only.
    Write-Control "$packet\Run.cmd" headless
    $launcher = (Get-FileHash -LiteralPath "$packet\Run.cmd").Hash
    Invoke-Case headless after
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
    $packetStatus = if ($packetOwned) { Remove-Fixture $packet } else { 'not-created' }
    $rootStatus = if ($owned) { Remove-Fixture $root } else { 'not-created' }
    Write-Output "packet-cleanup=$packetStatus root-cleanup=$rootStatus"
    if ($packetStatus -eq 'failed' -or $rootStatus -eq 'failed') { $passed=$false }
}
if (!$passed) { exit 1 }
exit 0
