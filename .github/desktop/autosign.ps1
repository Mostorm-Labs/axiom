$ErrorActionPreference = 'Stop'
$stageCode = 31
try {
    . "$PSScriptRoot/compatibility.ps1"
    $rootBase = if ($env:GITHUB_JOB -ceq 'build-windows') { $env:AXIOM_WINDOWS_RUN_ROOT } else { $env:RUNNER_TEMP }
    $base = Join-Path $rootBase "sdk-$env:GITHUB_RUN_ID"
    if ($env:GITHUB_JOB -cin 'rehearse','build-windows') { $base = Join-Path $base 'product' }
    if ($PWD.Path -ieq "$base\EXE\autosign") { $names = @('axiom_example.exe') }
    elseif ($PWD.Path -ieq "$base\DLL\autosign") { $names = @('axiom.dll') }
    else { throw 'Unexpected signing scope' }
    if ($env:GITHUB_JOB -cnotin 'rehearse','diagnostic','build-windows' -or
        ($env:GITHUB_JOB -eq 'diagnostic' -and $env:GITHUB_REF -cne 'refs/heads/luckievan/ci01-preinstalled') -or
        ($env:GITHUB_JOB -ceq 'build-windows' -and ($env:GITHUB_REF -cnotmatch '^refs/tags/v[0-9]+\.[0-9]+\.[0-9]+(?:-rc\.[1-9][0-9]*)?$' -or
            $env:CI01_ADMITTED -cne "$env:GITHUB_RUN_ID/$env:GITHUB_SHA")) -or
        ($env:GITHUB_JOB -cne 'build-windows' -and $env:GITHUB_REF -cnotin 'refs/heads/main','refs/heads/luckievan/ci01-preinstalled') -or
        $env:RUNNER_NAME -cne 'windows-ci-01' -or $env:COMPUTERNAME -ine 'DESKTOP-K2JOAVI' -or
        $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$') { throw 'Unexpected signing scope' }
    $toolRoot = 'C:\DevTools\AutoSigning'
    $stageCode = 32
    $leaf = Get-RxLeaf
    if (!(Test-AxiomLeaf $leaf $env:AXIOM_RUN_SIGNER_DIGEST)) { throw 'Unexpected AutoSign certificate' }
    $stageCode = 33
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $service = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $service,'FullControl','ContainerInherit, ObjectInherit','None','Allow'))
    $stage = Join-Path $PWD.Path 'private'
    if (Test-Path -LiteralPath $stage) { throw 'Stale signing directory' }
    [IO.Directory]::CreateDirectory($stage,$acl) | Out-Null
    $stageCode = 34
    $receipt = Join-Path $(if ($env:GITHUB_JOB -ceq 'build-windows') { $env:AXIOM_WINDOWS_RUN_ROOT } else { $env:RUNNER_TEMP }) "axiom-check-$env:GITHUB_RUN_ID"
    $lines = [IO.File]::ReadAllLines($receipt)
    if ($lines.Count -ne 2) { throw 'Missing rehearsal snapshot' }
    $stageCode = 35
    Copy-SessionTools $toolRoot $stage $lines[1]
    $stageCode = 36
    $queue = New-Item -ItemType Directory (Join-Path $stage 'all_files')
    foreach ($name in $names) {
        [IO.File]::Copy((Join-Path $PWD.Path $name),(Join-Path $queue.FullName $name))
    }
    if (@(Get-ChildItem -Force -LiteralPath $queue.FullName).Count -ne $names.Count) { throw 'Queue mismatch' }
    $stageCode = 37
    Push-Location -LiteralPath $stage
    try {
        $stageCode = 38
        & "$env:SystemRoot\System32\cmd.exe" /d /c 'call AutoSign.bat <NUL >NUL 2>&1'
        if ($LASTEXITCODE -ne 0) { $stageCode = 39; throw 'AutoSign returned failure' }
        $stageCode = 40
    } finally { Pop-Location }
} catch { exit $stageCode }
exit 0
