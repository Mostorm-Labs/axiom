param([switch]$Preflight)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\require-runner.ps1"
. "$PSScriptRoot\identity.ps1"
$access = [Security.AccessControl.DirectorySecurity]::new()
$access.SetAccessRuleProtection($true, $false)
$access.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($identity,'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
$access.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($ui,'ReadAndExecute','ContainerInherit,ObjectInherit','None','Allow'))
$inWorkspace = $env:GITHUB_JOB -ceq 'build-windows'
if ($inWorkspace) {
    $dir = $env:AXIOM_WINDOWS_RUN_ROOT
    $name = [IO.Path]::GetFileName($dir)
    if (!$dir -or [IO.Path]::GetDirectoryName($dir) -ine $env:ProgramData -or
        $name -cnotmatch '^AxiomUI-([0-9a-f]{32})$') { throw 'Invalid desktop workspace' }
    $id = $Matches[1]
    if (!(Test-Path -LiteralPath $dir -PathType Container) -or
        ((Get-Item -LiteralPath $dir -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Invalid desktop workspace' }
    foreach ($name in 'preflight.ps1','Run.cmd','request.zip','response.json','installed.json','unpacked.json','ui.xml') {
        if (Test-Path -LiteralPath (Join-Path $dir $name)) { throw 'Stale desktop packet' }
    }
} else {
    $id = [guid]::NewGuid().ToString('N')
    $dir = Join-Path $env:ProgramData "AxiomUI-$id"
    if (Test-Path -LiteralPath $dir) { throw 'Collision' }
    [IO.Directory]::CreateDirectory($dir,$access) | Out-Null
}
function Grant-DesktopFile($path, $rights) {
    $acl = [Security.AccessControl.FileSecurity]::new()
    $acl.SetAccessRuleProtection($true,$false)
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($identity,'FullControl','Allow'))
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($ui,$rights,'Allow'))
    [IO.File]::SetAccessControl($path,$acl)
}
try {
    if ($env:GITHUB_JOB -cin 'rehearse','build-windows') {
        [IO.File]::WriteAllText("$env:EVIDENCE/owned.txt","$env:GITHUB_RUN_ID/$env:GITHUB_SHA/$id")
    }
    if (!$Preflight) {
        $zip = Join-Path $dir 'request.zip'
        [IO.File]::Copy("$env:ROOT\request.zip",$zip,$false)
        $sha = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
    }
    foreach ($name in 'response.json','installed.json','unpacked.json','ui.xml') {
        $out = Join-Path $dir $name
        [IO.File]::WriteAllText($out,'')
        if ($inWorkspace) { Grant-DesktopFile $out 'ReadAndExecute,Write' }
        else {
            $file = Get-Acl -LiteralPath $out
            $file.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($ui,'Write','Allow'))
            Set-Acl -LiteralPath $out -AclObject $file
        }
    }
    if ($Preflight) {
        [IO.File]::Copy("$PSScriptRoot\preflight.ps1", "$dir\preflight.ps1")
        $digest = (Get-FileHash "$dir\preflight.ps1").Hash
        "id=$id","launcher=$digest" | Out-File -FilePath $env:GITHUB_OUTPUT -Encoding utf8 -Append
        return
    }
    $request = Get-Content -Raw "$env:ROOT\packet\request.json" | ConvertFrom-Json
    Push-Location -LiteralPath $dir
    try {
        & "$env:ROOT\v\Scripts\python.exe" -I -B "$PSScriptRoot\make_worker.py" $env:GITHUB_RUN_ID $id $sha
        if ($LASTEXITCODE) { throw 'Could not pin desktop worker' }
    } finally { Pop-Location }
    if ($inWorkspace) {
        Grant-DesktopFile "$dir\request.zip" 'ReadAndExecute'
        Grant-DesktopFile "$dir\Run.cmd" 'ReadAndExecute'
    }
    $launcher = (Get-FileHash -LiteralPath "$dir\Run.cmd").Hash
    "build=$($request.build)","launcher=$launcher","id=$id","sha=$sha","dll=$($request.dll)","adapter=$($request.adapter)" | Out-File -FilePath $env:GITHUB_OUTPUT -Encoding utf8 -Append
    Write-Output "::notice::AxiomUI-$id SHA256=$sha"
} catch {
    if ($inWorkspace) {
        foreach ($name in 'preflight.ps1','Run.cmd','request.zip','response.json','installed.json','unpacked.json','ui.xml') {
            [IO.File]::Delete((Join-Path $dir $name))
        }
    } else { Remove-Item -LiteralPath $dir -Recurse -Force }
    throw
}
