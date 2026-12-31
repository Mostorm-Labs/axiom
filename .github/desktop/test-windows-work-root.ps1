# Isolated Windows fixture: no host configuration, signing, or service access.
$ErrorActionPreference = 'Stop'
$fixture = Join-Path $env:RUNNER_TEMP ('axiom-workroot-test-' + [guid]::NewGuid().ToString('N'))
if (Test-Path -LiteralPath $fixture) { throw 'fixture collision' }
[IO.Directory]::CreateDirectory($fixture) | Out-Null
try {
    $current = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $extra = [Security.Principal.SecurityIdentifier]::new('S-1-5-21-1-2-3-9000')
    $ui = [Security.Principal.SecurityIdentifier]::new('S-1-5-21-1-2-3-9001')
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetOwner($current); $acl.SetAccessRuleProtection($true,$false)
    foreach ($sid in @($current.Value,'S-1-5-18','S-1-5-32-544',$extra.Value) | Select-Object -Unique) {
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
            [Security.Principal.SecurityIdentifier]::new($sid),'FullControl','ContainerInherit,ObjectInherit','None','Allow'))
    }
    $parent = Join-Path $fixture 'data'
    [IO.Directory]::CreateDirectory($parent,$acl) | Out-Null
    $env:ProgramData = $parent
    $env:RUNNER_NAME = 'windows-ci-01'; $env:GITHUB_JOB = 'build-windows'
    $env:GITHUB_RUN_ID = '42'; $env:GITHUB_RUN_ATTEMPT = '1'
    $env:GITHUB_WORKSPACE = Join-Path $fixture 'checkout'
    $source = Join-Path $env:GITHUB_WORKSPACE 'w42'
    [IO.Directory]::CreateDirectory($source) | Out-Null
    & git init -q $source
    if ($LASTEXITCODE) { throw 'fixture git init failed' }
    [IO.File]::WriteAllText((Join-Path $source 'fixture.txt'),'reviewed')
    & git -C $source add fixture.txt
    if ($LASTEXITCODE) { throw 'fixture git add failed' }
    & git -C $source -c user.name=fixture -c user.email=fixture@example.invalid commit -qm fixture
    if ($LASTEXITCODE) { throw 'fixture git commit failed' }
    & git -C $source sparse-checkout init --no-cone
    if ($LASTEXITCODE) { throw 'fixture sparse init failed' }
    & git -C $source sparse-checkout set --no-cone /fixture.txt
    if ($LASTEXITCODE) { throw 'fixture sparse set failed' }
    $env:GITHUB_SHA = (& git -C $source rev-parse HEAD).Trim()
    if ($LASTEXITCODE) { throw 'fixture git revision failed' }
    & git clone -q --no-hardlinks --local $source (Join-Path $env:GITHUB_WORKSPACE 'g42')
    if ($LASTEXITCODE) { throw 'fixture control clone failed' }
    $env:CONTROL_SHA = $env:GITHUB_SHA
    # Copy the real scripts and override only host calls with synthetic local state.
    $isolated = Join-Path $fixture 'isolated'; [IO.Directory]::CreateDirectory($isolated) | Out-Null
    Copy-Item "$PSScriptRoot/windows-work-root.ps1","$PSScriptRoot/compatibility.ps1" $isolated
    Add-Content -LiteralPath "$isolated/compatibility.ps1" -Value @'
function Get-AxiomMachineDesktopSid { return $env:FIXTURE_MACHINE_SID }
function Get-RxDesktopSid { if (!$env:FIXTURE_FALLBACK_SID) { throw 'missing identity' }; return $env:FIXTURE_FALLBACK_SID }
function Initialize-AxiomConsole {}
function Wait-AxiomConsole { return $true }
function Get-SessionStatus($state) { $state.owner = $env:FIXTURE_SESSION_SID; return 'SESSION_CONFIRMED' }
function Test-OrdinaryDesktop($sid) { return $true }
'@
    $workroot = Join-Path $isolated 'windows-work-root.ps1'
    $env:AXIOM_UI_SID = ''; $env:FIXTURE_MACHINE_SID = ''
    $env:FIXTURE_FALLBACK_SID = $ui.Value; $env:FIXTURE_SESSION_SID = $ui.Value
    $env:GITHUB_ENV = Join-Path $fixture 'env'; $env:GITHUB_OUTPUT = Join-Path $fixture 'output'
    & $workroot create
    $line = [IO.File]::ReadAllLines($env:GITHUB_ENV) | Where-Object { $_ -like 'AXIOM_WINDOWS_RUN_ROOT=*' }
    if (@($line).Count -ne 1) { throw 'missing workspace output' }
    $env:AXIOM_WINDOWS_RUN_ROOT = $line.Substring('AXIOM_WINDOWS_RUN_ROOT='.Length)
    & "$PSScriptRoot/windows-work-source.ps1"
    foreach ($name in 'g42','w42') {
        if ([IO.File]::ReadAllText((Join-Path $env:AXIOM_WINDOWS_RUN_ROOT "$name/fixture.txt")) -cne 'reviewed') { throw 'wrong staged source' }
    }
    $env:AXIOM_PRIVATE_DIRECTORY = Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'sdk-42'
    & "$PSScriptRoot/windows-private.ps1"
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $env:AXIOM_PRIVATE_DIRECTORY -PathType Container)) { throw 'private directory failed' }
    $env:AXIOM_PRIVATE_DIRECTORY = Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'sdk-43'
    & "$PSScriptRoot/windows-private.ps1"
    if ($LASTEXITCODE -eq 0 -or (Test-Path -LiteralPath $env:AXIOM_PRIVATE_DIRECTORY)) { throw 'foreign directory accepted' }
    # Exercise the unchanged installed endpoint's packet cleanup without a desktop or signer.
    $mock = Join-Path $fixture 'dispatch'; [IO.Directory]::CreateDirectory($mock) | Out-Null
    Copy-Item -LiteralPath "$PSScriptRoot/dispatch.ps1" -Destination "$mock/dispatch.ps1"
    [IO.File]::WriteAllText((Join-Path $mock 'require-runner.ps1'), '# synthetic scope')
    $env:PACKET_ID = ([IO.Path]::GetFileName($env:AXIOM_WINDOWS_RUN_ROOT)).Substring(8)
    foreach ($round in 'unsigned','signed') {
        [IO.File]::WriteAllText((Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'request.zip'), $round)
        [IO.File]::WriteAllText((Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'response.json'), '')
        & "$mock/dispatch.ps1" -CleanupOnly
        if (!(Test-Path -LiteralPath (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'sdk-42')) -or
            (Test-Path -LiteralPath (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'request.zip'))) { throw 'packet cleanup failed' }
    }
    $env:PACKET_ID = 'f' * 32; $foreign = $false
    try { & "$mock/dispatch.ps1" -CleanupOnly } catch { $foreign = $true }
    if (!$foreign) { throw 'foreign packet cleanup accepted' }
    $actual = [IO.Directory]::GetAccessControl($env:AXIOM_WINDOWS_RUN_ROOT)
    if (!$actual.AreAccessRulesProtected -or @($actual.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier]) | Where-Object { $_.IdentityReference.Value -eq $extra.Value }).Count) { throw 'unsafe workspace inheritance' }
    $collision = $false
    try { & $workroot create } catch { $collision = $true }
    if (!$collision) { throw 'workspace collision accepted' }
    $env:GITHUB_RUN_ATTEMPT = '2'; $wrong = $false
    try { & $workroot cleanup } catch { $wrong = $true }
    if (!$wrong -or !(Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT)) { throw 'foreign cleanup accepted' }
    $env:GITHUB_RUN_ATTEMPT = '1'
    # Execute the real private-directory invocation expression with a rejecting child.
    $script = Get-Content -LiteralPath "$PSScriptRoot/windows-tools.ps1" -Raw
    $match = [regex]::Match($script, '(?m)^  try \{ & "\$PSScriptRoot\\windows-private\.ps1";[^\r\n]+')
    if (!$match.Success) { throw 'missing private invocation' }
    $reject = Join-Path $fixture 'reject'; [IO.Directory]::CreateDirectory($reject) | Out-Null
    [IO.File]::WriteAllText((Join-Path $reject 'windows-private.ps1'), 'exit 7')
    [IO.File]::WriteAllText((Join-Path $reject 'invoke.ps1'), $match.Value + "`nNew-Item -ItemType Directory -Path `$env:AXIOM_SENTINEL | Out-Null`n")
    $env:AXIOM_SENTINEL = Join-Path $fixture 'sentinel'
    $blocked = $false
    try { & "$reject/invoke.ps1" } catch { $blocked = $true }
    if (!$blocked -or (Test-Path -LiteralPath $env:AXIOM_SENTINEL)) { throw 'nonzero exit was ignored' }
    & $workroot cleanup
    if (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'workspace cleanup failed' }
    # Bad, missing, conflicting and foreign desktop identities fail before directory creation.
    foreach ($case in 'missing','malformed','conflict','foreign') {
        $env:AXIOM_UI_SID = ''; $env:FIXTURE_MACHINE_SID = ''
        $env:FIXTURE_FALLBACK_SID = $ui.Value; $env:FIXTURE_SESSION_SID = $ui.Value
        switch ($case) {
            missing { $env:FIXTURE_FALLBACK_SID = '' }
            malformed { $env:AXIOM_UI_SID = 'invalid' }
            conflict { $env:AXIOM_UI_SID = $extra.Value; $env:FIXTURE_MACHINE_SID = $ui.Value }
            foreign { $env:FIXTURE_SESSION_SID = $extra.Value }
        }
        $rejected = $false
        try { & $workroot create } catch { $rejected = $true }
        if (!$rejected -or (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT)) { throw "identity rejection failed: $case" }
    }
    $env:AXIOM_UI_SID = ''; $env:FIXTURE_MACHINE_SID = $ui.Value
    $env:FIXTURE_FALLBACK_SID = ''; $env:FIXTURE_SESSION_SID = $ui.Value
    & $workroot create
    & $workroot cleanup
    if (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'machine identity cleanup failed' }
    $env:FIXTURE_MACHINE_SID = ''; $env:FIXTURE_FALLBACK_SID = $ui.Value
    $env:GITHUB_ENV = Join-Path $fixture 'missing/env'
    $failed = $false
    try { & $workroot create } catch { $failed = $true }
    if (!$failed -or (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT)) { throw 'failed creation left workspace' }
    $global:LASTEXITCODE = 0
    Write-Output 'workspace=ok collision=rejected wrong-batch=rejected inherited-extra=excluded exit=rejected cleanup=removed failed-create=removed'
} finally {
    if (Test-Path -LiteralPath $fixture) { Remove-Item -LiteralPath $fixture -Recurse -Force }
}
