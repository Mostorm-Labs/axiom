[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9._-]{0,63}$')][string]$Task,
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-f]{40}$')][string]$Revision,
    [Parameter(Mandatory)][string]$Root,
    [string]$OriginBranch,
    [string]$RegistrationDirectory,
    [string]$NodeDirectory,
    [string]$PowerShellDirectory,
    [string]$SemanticStore,
    [string]$SkiaInstallRoot,
    [switch]$Offline,
    [switch]$WithCodex,
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9._-]{0,79}$')][string]$PackageVersion
)

$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path -LiteralPath $Root).Path
$project = 'axiom'
$repository = 'https://github.com/Mostorm-Labs/axiom.git'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$pin = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'axfoundation.lock.json') -Raw | ConvertFrom-Json
$tools = Join-Path $Root "tools\axfoundation\$($pin.version)"
$lock = Join-Path $tools 'lock.ps1'
$workspace = Join-Path $tools 'workspace.ps1'
$status = Join-Path $tools 'status.ps1'
$registered = @{}
if ($RegistrationDirectory) { $registered.RegistrationDirectory = $RegistrationDirectory }

function Invoke-FoundationJson([string]$Script, [hashtable]$Options) {
    $global:LASTEXITCODE = 0
    $output = & $Script -Root $Root @registered @Options -Json
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $Script -Leaf) exited $LASTEXITCODE. $($output -join ' ')" }
    $output | ConvertFrom-Json
}

function Assert-ToolManifest {
    $manifestPath = Join-Path $tools 'release.json'
    if ((Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash -ine $pin.manifestSha256) {
        throw 'The installed axfoundation manifest differs from the Axiom pin.'
    }
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    foreach ($entry in $manifest.files) {
        $file = Join-Path $tools $entry.path
        if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ine $entry.sha256) {
            throw "The installed axfoundation file differs from the pinned manifest: $($entry.path)"
        }
    }
}

function Get-InstalledToolchain {
    if ($env:VCToolsVersion -notlike '14.51.*' -or ([string]$env:WindowsSDKVersion).TrimEnd('\') -ne '10.0.26100.0' -or
        $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        $compiler = & $vswhere -products '*' -prerelease -find 'VC\Tools\MSVC\14.51.*\bin\Hostx64\x64\cl.exe' |
            Select-Object -First 1
        if (!$compiler) { throw 'MSVC 14.51 x64 is required. Check the machine toolchain before installing anything.' }
        $installation = $compiler.Substring(0, $compiler.IndexOf('\VC\Tools\MSVC\'))
        $shell = Join-Path $installation 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
        Import-Module -Name $shell
        Enter-VsDevShell -VsInstallPath $installation -SkipAutomaticLocation `
            -DevCmdArguments '-arch=x64 -host_arch=x64 -vcvars_ver=14.51 -winsdk=10.0.26100.0' | Out-Host
    }
    if ($env:VCToolsVersion -notlike '14.51.*' -or ([string]$env:WindowsSDKVersion).TrimEnd('\') -ne '10.0.26100.0' -or
        $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
        throw 'The selected toolchain must be MSVC 14.51 x64 and Windows SDK 10.0.26100.0.'
    }
    Get-Command cl.exe,MSBuild.exe,cmake.exe,ninja.exe,python.exe,node.exe,npm.cmd -ErrorAction Stop | Out-Host
    $node = (& node.exe -p 'process.versions.node').Trim()
    $arch = (& node.exe -p 'process.arch').Trim()
    if ($arch -ne 'x64' -or [version]$node -lt [version]'22.14') {
        throw 'This RNW host requires an installed x64 Node 22.14 or newer. Use -NodeDirectory to select it.'
    }
    $pythonVersion = & python.exe -c 'import sys; print(sys.version_info[:2] >= (3, 12))'
    if ($LASTEXITCODE -ne 0 -or $pythonVersion -ne 'True') { throw 'Python 3.12 or newer is required.' }
    "MSVC-$($env:VCToolsVersion)-SDK-10.0.26100.0-node-$node"
}

function Assert-FreeSpace([string]$Directory, [long]$Budget) {
    $drive = [IO.DriveInfo]::new([IO.Path]::GetPathRoot($Directory))
    if ($drive.AvailableFreeSpace -lt ($reserve + $Budget)) {
        throw ('{0:N2} GiB free on {1}. This step estimates {2:N2} GiB plus the registered {3:N2} GiB reserve.' -f `
            ($drive.AvailableFreeSpace / 1GB), $drive.Name, ($Budget / 1GB), ($reserve / 1GB))
    }
}

function Invoke-BuildStep([string]$Executable, [string[]]$Arguments) {
    # Windows PowerShell represents native stderr as ErrorRecords when redirected.
    $ErrorActionPreference = 'Continue'
    & $Executable @Arguments 2>&1 | ForEach-Object { $_.ToString() } |
        Tee-Object -FilePath $buildLog -Append | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "$Executable exited $LASTEXITCODE. See $buildLog" }
}

function New-TaskDirectory([string]$Base, [string[]]$Parts) {
    $directory = Get-Item -LiteralPath $Base -Force
    foreach ($part in $Parts) {
        $path = Join-Path $directory.FullName $part
        if (!(Test-Path -LiteralPath $path)) { [IO.Directory]::CreateDirectory($path) | Out-Null }
        $directory = Get-Item -LiteralPath $path -Force
        if (!$directory.PSIsContainer -or ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Expected a regular task directory at $path"
        }
    }
    $directory.FullName
}

if ($Task.EndsWith('.') -or ($PackageVersion -and $PackageVersion.EndsWith('.'))) { throw 'Use a stable task and version directory name.' }
Assert-ToolManifest
$device = Invoke-FoundationJson $status @{ Project = $project; Task = $Task }
if ($device.toolVersion -ne $pin.version) { throw "The registered axfoundation version must be $($pin.version)." }
$reserve = [long]($device.disk.deferGiB * 1GB)
$repoState = Invoke-FoundationJson $workspace @{ Action = 'Inspect'; Project = $project; Task = $Task;
    Repository = $repository }
if (!$repoState.workspace -or (Resolve-Path -LiteralPath $repoState.workspace.source).Path -ne $repo) {
    throw "Run this script from the registered Axiom workspace for task $Task."
}
foreach ($toolDirectory in $NodeDirectory, $PowerShellDirectory) {
    if ($toolDirectory) { $env:PATH = "$(Resolve-Path -LiteralPath $toolDirectory);$env:PATH" }
}
$toolchain = Get-InstalledToolchain
if (!$SemanticStore) { $SemanticStore = $env:AXIOM_SDK_STORE }
if (!$SemanticStore) { $SemanticStore = Join-Path $Root 'cache\axiom-sdk' }
$env:AXIOM_SDK_STORE = $SemanticStore

$lease = Invoke-FoundationJson $lock @{ Action = 'Acquire'; Scope = 'Workspace'; Project = $project; Task = $Task }
try {
    $actual = & git -C $repo rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw 'Unable to read the registered workspace HEAD.' }
    $dirty = & git -C $repo status --porcelain=v1 --untracked-files=normal
    if ($LASTEXITCODE -ne 0 -or $dirty) { throw 'The registered workspace must be clean before building.' }
    if ($OriginBranch) {
        $ref = "refs/heads/$OriginBranch"
        & git check-ref-format $ref
        if ($LASTEXITCODE -ne 0) { throw 'Use an origin branch name such as main or team/feature.' }
        & git -C $repo fetch --no-tags --no-recurse-submodules origin $ref | Out-Host
        if ($LASTEXITCODE -ne 0) { throw "Could not fetch $ref from origin." }
        & git -C $repo merge-base --is-ancestor $Revision FETCH_HEAD
        if ($LASTEXITCODE -ne 0) { throw "Requested commit $Revision is absent from $ref on origin." }
        if ($actual -cne $Revision) {
            & git -C $repo merge --ff-only $Revision | Out-Host
            if ($LASTEXITCODE -ne 0) { throw 'The worktree can advance only by fast-forward.' }
            $actual = & git -C $repo rev-parse HEAD
        }
    }
    if ($LASTEXITCODE -ne 0 -or $actual -cne $Revision) { throw "Checkout SHA must match $Revision." }
    $hostDirectory = Join-Path $repo 'demos\react-native\hosts\windows'
    $relativeOutput = 'demos\react-native\hosts\windows\windows\x64\Release'
    $hostOutput = Join-Path $repo $relativeOutput
    $hostStamp = Join-Path $hostDirectory 'node_modules\.axiom-rnw-install'
    $coldBuild = !(Test-Path -LiteralPath $hostStamp) -or
        !(Test-Path -LiteralPath (Join-Path $hostOutput 'AxiomRNPhysical.exe'))
    Assert-FreeSpace $repo $(if ($coldBuild) { 5GB } else { 1GB })

    $runId = ([DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')) + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 8)
    $logs = New-TaskDirectory $Root @('logs', $project, $Task, $runId)
    $buildLog = Join-Path $logs 'build.log'
    $work = New-TaskDirectory $Root @('temp', $project, $Task, $runId)
    $install = Join-Path $work 'native-install'
    $buildOptions = @{ Action = 'Build'; Project = $project; Task = $Task; LeaseId = $lease.id;
        Platform = 'windows'; Architecture = 'x64'; Configuration = 'Release'; Toolchain = $toolchain;
        ExpectedCommit = $Revision }
    $native = Invoke-FoundationJson $workspace ($buildOptions + @{ Target = 'native-sdk'; Generator = 'Ninja' })
    $demo = Invoke-FoundationJson $workspace ($buildOptions + @{ Target = 'rnw-demo'; Generator = 'MSBuild';
        InPlace = $true; OutputDirectory = $relativeOutput })
    if ($demo.build.path -ne $hostOutput) { throw 'The registered RNW output does not match the project layout.' }

    $arguments = @('tools/release/build_native_sdk.py', '--target', 'windows-x64', '--build', $native.build.path,
        '--output', $install)
    if ($SkiaInstallRoot) { $arguments += @('--skia-install-root', $SkiaInstallRoot) }
    else { $arguments += @('--skia-cache', (Join-Path $Root 'cache\axiom-skia')) }
    if ($Offline) { $arguments += '--offline' }
    Push-Location -LiteralPath $repo
    try {
        Invoke-BuildStep python.exe $arguments
        $null = Invoke-FoundationJson $lock @{ Action = 'Heartbeat'; Scope = 'Workspace'; Project = $project;
            Task = $Task; LeaseId = $lease.id }
        Assert-FreeSpace $repo $(if ($coldBuild) { 4608MB } else { 1GB })
        $arguments = @('demos/react-native/prepare.py', 'windows', '--native-install', $install, '--reuse-npm')
        if ($Offline) { $arguments += '--offline' }
        Invoke-BuildStep python.exe $arguments
        Assert-FreeSpace $repo $(if ($coldBuild) { 3584MB } else { 512MB })
        $hostArguments = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File',
            (Join-Path $hostDirectory 'build.ps1'))
        if ($WithCodex) { $hostArguments += '-WithCodex' }
        if ($Offline) { $hostArguments += '-Offline' }
        Invoke-BuildStep powershell.exe $hostArguments
        $report = [ordered]@{ project = $project; task = $Task; revision = $actual; workspace = $repo;
            nativeBuild = $native.build.path; nativeInstall = $install; rnwOutput = $hostOutput;
            toolchain = $toolchain; package = $null; log = $buildLog; freeBytes = $null }
        $receipt = Join-Path $logs 'rnw-build.json'
        try {
            if ($PackageVersion) {
                Assert-FreeSpace $Root 512MB
                $output = Join-Path $work 'package'
                $package = & python.exe tools/windows-remote/package_rnw.py --source $hostOutput --native-install $install `
                    --output $output --version $PackageVersion --revision $actual
                if ($LASTEXITCODE -ne 0) { throw "Could not package $hostOutput." }
                $report.package = $package | ConvertFrom-Json
            }
        } catch {
            throw "The RNW build succeeded and packaging stopped. Build receipt $receipt. $($_.Exception.Message)"
        } finally {
            $report.freeBytes = ([IO.DriveInfo]::new([IO.Path]::GetPathRoot($Root))).AvailableFreeSpace
            $json = $report | ConvertTo-Json -Depth 5
            $json | Set-Content -LiteralPath $receipt -Encoding UTF8
        }
        $json
    } finally { Pop-Location }
} finally {
    $null = Invoke-FoundationJson $lock @{ Action = 'Release'; Scope = 'Workspace'; Project = $project;
        Task = $Task; LeaseId = $lease.id }
}
