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
    Remove-Item Env:AXIOM_UI_SID -ErrorAction SilentlyContinue
    $env:GITHUB_ENV = Join-Path $fixture 'env'; $env:GITHUB_OUTPUT = Join-Path $fixture 'output'
    & "$PSScriptRoot/windows-work-root.ps1" create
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
    # Exercise the real recipient resolver with isolated task and endpoint doubles.
    . "$PSScriptRoot/desktop-recipient.ps1"
    $endpointName = 'synthetic-endpoint'
    $task = [pscustomobject]@{Definition=[pscustomobject]@{Principal=[pscustomobject]@{UserId=$ui.Value}}}
    $folder = [pscustomobject]@{Task=$task}
    $folder | Add-Member ScriptMethod GetTask { param($name) return $this.Task }
    function Resolve-EndpointAccount($name) { if ($name -eq 'synthetic-user') { return $ui.Value }; throw 'unresolvable' }
    function Get-DesktopEndpoint($folder,$sid) { if ($env:FIXTURE_REJECT_ENDPOINT -eq 'true') { throw 'endpoint unavailable' }; return $folder.Task }
    Remove-Item Env:AXIOM_UI_SID -ErrorAction SilentlyContinue
    if ((Get-AxiomDesktopRecipient $folder $current).Value -cne $ui.Value) { throw 'recipient SID failed' }
    $task.Definition.Principal.UserId = 'synthetic-user'
    if ((Get-AxiomDesktopRecipient $folder $current).Value -cne $ui.Value) { throw 'recipient name failed' }
    $task.Definition.Principal.UserId = $extra.Value
    if ((Get-AxiomDesktopRecipient $folder $current).Value -cne $extra.Value) { throw 'alternate recipient failed' }
    foreach ($case in 'invalid','service','unavailable') {
        $task.Definition.Principal.UserId = if ($case -eq 'service') { $current.Value } elseif ($case -eq 'invalid') { 'invalid-user' } else { $ui.Value }
        $env:FIXTURE_REJECT_ENDPOINT = if ($case -eq 'unavailable') { 'true' } else { 'false' }
        $rejected = $false
        try { $null = Get-AxiomDesktopRecipient $folder $current } catch { $rejected = $true }
        if (!$rejected) { throw "recipient rejection failed: $case" }
    }
    Remove-Item Env:FIXTURE_REJECT_ENDPOINT -ErrorAction SilentlyContinue
    # A synthetic endpoint may list and traverse this root but receives no inheritable access.
    . "$PSScriptRoot/workspace-access.ps1"
    # Simulate the service's Set-Acl failure even on an elevated hosted runner.
    # Exercise the actual filesystem DACL twice, as in unsigned and signed rounds.
    & {
        function Set-Acl { throw [Security.AccessControl.PrivilegeNotHeldException]::new('SeSecurityPrivilege') }
        $denied = $false
        try { Set-Acl -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT -AclObject (Get-Acl -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) }
        catch [Security.AccessControl.PrivilegeNotHeldException] { $denied = $true }
        if (!$denied) { throw 'Privilege denial fixture failed' }
        foreach ($phase in 'unsigned','signed') {
            Grant-AxiomWorkspaceTraversal $env:AXIOM_WINDOWS_RUN_ROOT $ui
        }
    }
    $rootRules = @((Get-Acl -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT).GetAccessRules($true,$false,[Security.Principal.SecurityIdentifier]) | Where-Object { $_.IdentityReference.Value -eq $ui.Value })
    $expected = [Security.AccessControl.FileSystemRights]'ReadAttributes,Traverse,ListDirectory,Synchronize'
    if ($rootRules.Count -ne 1 -or $rootRules[0].AccessControlType -ne 'Allow' -or
        $rootRules[0].FileSystemRights -ne $expected -or $rootRules[0].InheritanceFlags -ne 'None') { throw 'unsafe endpoint root access' }
    $privateRules = @((Get-Acl -LiteralPath $env:AXIOM_PRIVATE_DIRECTORY).GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier]) | Where-Object { $_.IdentityReference.Value -eq $ui.Value })
    if ($privateRules.Count) { throw 'endpoint inherited private access' }
    Write-Output 'handoff-dacl=ok repeated-grant=ok private=isolated'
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
        Grant-AxiomPacketFile (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'request.zip') 'ReadAndExecute' $current $ui
        Grant-AxiomPacketFile (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'response.json') 'ReadAndExecute,Write' $current $ui
        $requestRules = @((Get-Acl -LiteralPath (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'request.zip')).GetAccessRules($true,$false,[Security.Principal.SecurityIdentifier]) | Where-Object { $_.IdentityReference.Value -eq $ui.Value })
        if ($requestRules.Count -ne 1 -or ($requestRules[0].FileSystemRights -band [Security.AccessControl.FileSystemRights]::WriteData)) { throw 'unsafe request access' }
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
    try { & "$PSScriptRoot/windows-work-root.ps1" create } catch { $collision = $true }
    if (!$collision) { throw 'workspace collision accepted' }
    $env:GITHUB_RUN_ATTEMPT = '2'; $wrong = $false
    try { & "$PSScriptRoot/windows-work-root.ps1" cleanup } catch { $wrong = $true }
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
    & "$PSScriptRoot/windows-work-root.ps1" cleanup
    if (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'workspace cleanup failed' }
    # Endpoint rejection cannot produce a packet, and the run root remains cleanable.
    & "$PSScriptRoot/windows-work-root.ps1" create
    $task.Definition.Principal.UserId = $ui.Value; $env:FIXTURE_REJECT_ENDPOINT = 'true'
    $rejected = $false
    try { $null = Get-AxiomDesktopRecipient $folder $current } catch { $rejected = $true }
    if (!$rejected -or (Test-Path -LiteralPath (Join-Path $env:AXIOM_WINDOWS_RUN_ROOT 'request.zip'))) { throw 'endpoint failure was accepted' }
    Remove-Item Env:FIXTURE_REJECT_ENDPOINT -ErrorAction SilentlyContinue
    & "$PSScriptRoot/windows-work-root.ps1" cleanup
    if (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'failed endpoint cleanup failed' }
    # Reproduce both Actions checkouts with a local, filtered depth-one fetch.
    function Invoke-FixtureGit {
        & git @args
        if ($LASTEXITCODE -ne 0) { throw 'Git source fixture failed' }
    }
    $repo = Join-Path $fixture 'origin'
    Invoke-FixtureGit init -q $repo
    Invoke-FixtureGit -C $repo config uploadpack.allowFilter true
    Invoke-FixtureGit -C $repo -c user.name=fixture -c user.email=fixture@example.invalid commit --allow-empty -qm parent
    foreach ($file in 'tools/check','.github/desktop/check','sdk/product','docs/excluded','verification/corpus/excluded',
                        'assets/fonts/imported/Xiaolai/Xiaolai-Regular.ttf','assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf') {
        $path = Join-Path $repo $file
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path)) | Out-Null
        [IO.File]::WriteAllText($path, $file)
    }
    Invoke-FixtureGit -C $repo add .
    Invoke-FixtureGit -C $repo -c user.name=fixture -c user.email=fixture@example.invalid commit -qm reviewed
    $env:GITHUB_SHA = Invoke-FixtureGit -C $repo rev-parse HEAD
    $env:CONTROL_SHA = $env:GITHUB_SHA
    $env:GITHUB_WORKSPACE = Join-Path $fixture 'shallow'
    $url = ([Uri]::new($repo)).AbsoluteUri
    foreach ($name in 'g42','w42') {
        $source = Join-Path $env:GITHUB_WORKSPACE $name
        Invoke-FixtureGit init -q $source
        Invoke-FixtureGit -C $source remote add origin $url
        Invoke-FixtureGit -C $source -c protocol.version=2 fetch -q --no-tags --no-recurse-submodules --filter=blob:none --depth=1 origin $env:GITHUB_SHA
        if ($name -ceq 'g42') {
            Invoke-FixtureGit -C $source sparse-checkout set --cone tools .github/desktop
        } else {
            Invoke-FixtureGit -C $source config core.sparseCheckout true
            $patterns = @('/*','!/docs/','!/verification/fixtures/g5/','!/verification/corpus/',
                          '!/verification/evidence/','!/verification/pocs/',
                          '!/assets/fonts/imported/Xiaolai/Xiaolai-Regular.ttf',
                          '!/assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf')
            [IO.File]::WriteAllLines((Join-Path $source '.git/info/sparse-checkout'), $patterns, [Text.Encoding]::ASCII)
        }
        Invoke-FixtureGit -C $source checkout --quiet --detach $env:GITHUB_SHA
        $inventory = Invoke-FixtureGit --no-lazy-fetch -C $source rev-list --objects --missing=print HEAD
        if (!($inventory -match '^\?') -or (Invoke-FixtureGit -C $source rev-parse --is-shallow-repository) -cne 'true') {
            throw 'Fixture needs a real shallow partial checkout'
        }
        [IO.File]::WriteAllText((Join-Path $source 'tools/check'),'uncommitted')
    }
    # Staging must work offline and read the reviewed objects, not mutable files.
    Move-Item -LiteralPath $repo -Destination (Join-Path $fixture 'offline')
    $env:GITHUB_ENV = Join-Path $fixture 'shallow-env'
    & "$PSScriptRoot/windows-work-root.ps1" create
    $env:AXIOM_WINDOWS_RUN_ROOT = [IO.File]::ReadAllLines($env:GITHUB_ENV)[0].Substring('AXIOM_WINDOWS_RUN_ROOT='.Length)
    & {
        $OutputEncoding = [Text.UTF8Encoding]::new($true)
        & "$PSScriptRoot/windows-work-source.ps1"
        if (!$OutputEncoding.GetPreamble().Length) { throw 'Source staging leaked encoding changes' }
    }
    foreach ($name in 'g42','w42') {
        $target = Join-Path $env:AXIOM_WINDOWS_RUN_ROOT $name
        if ((Invoke-FixtureGit -C $target rev-parse HEAD) -cne $env:GITHUB_SHA -or
            (Invoke-FixtureGit -C $target rev-list --count HEAD) -cne '1' -or
            [IO.File]::ReadAllText((Join-Path $target 'tools/check')) -cne 'tools/check' -or
            !(Test-Path -LiteralPath (Join-Path $target '.github/desktop/check')) -or
            (Test-Path -LiteralPath (Join-Path $target 'sdk/product')) -ne ($name -ceq 'w42') -or
            (Test-Path -LiteralPath (Join-Path $target 'docs/excluded')) -or
            (Test-Path -LiteralPath (Join-Path $target '.git/objects/info/alternates'))) { throw 'Incorrect private source' }
    }
    & "$PSScriptRoot/windows-work-root.ps1" cleanup
    $patternsBefore = [IO.File]::ReadAllBytes((Join-Path $source '.git/info/sparse-checkout'))
    # Widen the requested scope without providing the omitted blob. Even a Git
    # checkout that exits zero must not let this proceed to private inputs.
    [IO.File]::WriteAllText((Join-Path $source '.git/info/sparse-checkout'),"/*`n")
    & "$PSScriptRoot/windows-work-root.ps1" create
    $rejected = $false
    try { & "$PSScriptRoot/windows-work-source.ps1" 2>$null } catch { $rejected = $true }
    if (!$rejected) { throw 'Missing required blob accepted' }
    & "$PSScriptRoot/windows-work-root.ps1" cleanup
    if (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'Incomplete source cleanup failed' }
    [IO.File]::WriteAllBytes((Join-Path $source '.git/info/sparse-checkout'), $patternsBefore)
    # A second reachable commit must not be packed with the reviewed snapshot.
    Invoke-FixtureGit -C $source -c user.name=fixture -c user.email=fixture@example.invalid commit --allow-empty -qm unrelated
    Invoke-FixtureGit -C $source branch unrelated
    Invoke-FixtureGit -C $source checkout --quiet --detach $env:GITHUB_SHA
    & "$PSScriptRoot/windows-work-root.ps1" create
    $rejected = $false
    try { & "$PSScriptRoot/windows-work-source.ps1" } catch { $rejected = $_.Exception.Message -ceq 'Unexpected source history' }
    if (!$rejected) { throw 'Unexpected source history was not rejected' }
    & "$PSScriptRoot/windows-work-root.ps1" cleanup
    if (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT) { throw 'Wrong history cleanup failed' }
    Write-Output 'shallow=ok cone=ok non-cone=ok missing-blob=rejected source-cleanup=removed'
    $env:GITHUB_ENV = Join-Path $fixture 'missing/env'
    $failed = $false
    try { & "$PSScriptRoot/windows-work-root.ps1" create } catch { $failed = $true }
    if (!$failed -or (Test-Path -LiteralPath $env:AXIOM_WINDOWS_RUN_ROOT)) { throw 'failed creation left workspace' }
    $global:LASTEXITCODE = 0
    Write-Output 'workspace=ok collision=rejected wrong-batch=rejected inherited-extra=excluded exit=rejected cleanup=removed failed-create=removed'
} finally {
    if (Test-Path -LiteralPath $fixture) { Remove-Item -LiteralPath $fixture -Recurse -Force }
}
