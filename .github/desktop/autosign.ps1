# Called only by finish.py for a verified pair inside an empty isolated staging directory.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compatibility.ps1"
if ($env:GITHUB_JOB -cne 'rehearse' -or $env:GITHUB_REF -cne 'refs/heads/main' -or
    $env:RUNNER_NAME -cne 'windows-ci-01' -or $env:COMPUTERNAME -ine 'DESKTOP-K2JOAVI' -or
    $env:GITHUB_RUN_ID -cnotmatch '^[1-9][0-9]*$' -or
    $PWD.Path -ine "$env:RUNNER_TEMP\sdk-$env:GITHUB_RUN_ID\autosign") { throw 'Unexpected signing scope' }
$toolRoot = 'C:\DevTools\AutoSigning'
$leaf = Get-RxLeaf
if (!(Test-AxiomLeaf $leaf $env:WINDOWS_SIGNER_SHA256)) { throw 'Unexpected AutoSign certificate' }
$acl = [Security.AccessControl.DirectorySecurity]::new()
$acl.SetAccessRuleProtection($true,$false)
$service = [Security.Principal.WindowsIdentity]::GetCurrent().User
$acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
    $service,'FullControl','ContainerInherit, ObjectInherit','None','Allow'))
$stage = Join-Path $PWD.Path 'private'
if (Test-Path -LiteralPath $stage) { throw 'Stale signing directory' }
[IO.Directory]::CreateDirectory($stage,$acl) | Out-Null
foreach ($name in 'AutoSign.bat','cer.cer','signtool.exe') {
    $file = Get-Item -LiteralPath (Join-Path $toolRoot $name) -Force
    if ($file.PSIsContainer -or !(Test-RxPath $file)) { throw 'Unexpected AutoSign source' }
    [IO.File]::Copy($file.FullName,(Join-Path $stage $name))
}
Assert-ReviewedTools $stage
$queue = New-Item -ItemType Directory (Join-Path $stage 'all_files')
foreach ($name in 'axiom.dll','axiom_example.exe') {
    [IO.File]::Copy((Join-Path $PWD.Path $name),(Join-Path $queue.FullName $name))
}
Push-Location -LiteralPath $stage
try {
    & "$env:SystemRoot\System32\cmd.exe" /d /c 'call AutoSign.bat <NUL >NUL 2>&1'
    if ($LASTEXITCODE -ne 0) { throw 'AutoSign returned failure' }
} finally { Pop-Location }
