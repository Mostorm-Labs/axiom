# Replay the actual job shell in a disposable checkout. Only -LiveRuntime downloads the pinned archive.
param([switch]$LiveRuntime)
$ErrorActionPreference = 'Stop'
$workflow = [IO.File]::ReadAllText((Resolve-Path .github/workflows/ci01-desktop-probe.yml))
$match = [regex]::Match($workflow, '(?s)shell: powershell\r?\n        run: \|\r?\n(.+?)\r?\n      - name:')
if (!$match.Success) { throw 'missing shell entry' }
$temp = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N'))
$checkout = Join-Path $temp 'probe-42'
$scripts = Join-Path $checkout '.github/desktop'
$entry = Join-Path $scripts 'unsigned-probe.ps1'
$step = Join-Path $temp 'step.ps1'
$console = [Console]::Out
$before = [Environment]::GetEnvironmentVariables()
try {
    $null = [IO.Directory]::CreateDirectory($scripts)
    $null = [IO.Directory]::CreateDirectory((Join-Path $checkout '.git'))
    [IO.File]::WriteAllText($step,$match.Groups[1].Value)
    $env:GITHUB_RUN_ID='42'; $env:GITHUB_RUN_ATTEMPT='1'; $env:GITHUB_SHA='a'*40
    $env:GITHUB_REF='refs/heads/main'; $env:GITHUB_JOB='build-windows'
    $env:GITHUB_WORKFLOW_REF='Mostorm-Labs/axiom/.github/workflows/ci01-desktop-probe.yml@refs/heads/main'
    $env:RUNNER_ENVIRONMENT='self-hosted'; $env:RUNNER_NAME='windows-ci-01'
    $env:ProgramData=$temp
    function Check-Entry($case,$expected,[int]$code=1) {
        $env:GITHUB_WORKSPACE=$temp
        $env:GH_TOKEN=$env:ACTIONS_RUNTIME_TOKEN=$env:FIXTURE_PRIVATE='sensitive'
        $capture=[IO.StringWriter]::new()
        [Console]::SetOut($capture)
        try {
            $output = & $step
            $result = $LASTEXITCODE
        } finally { [Console]::SetOut($console) }
        $actual=$capture.ToString().Trim() -replace '\r?\n',' '
        if ($output -or $result -ne $code -or $actual -cne "shell=entered environment=isolated $expected".Trim()) {
            if ($actual -cmatch 'probe=(python-[a-z]+|acl|directory-[a-z]+|request|launcher|grant|launch|task|response|desktop|compiler|complete) result=') {
                [Console]::WriteLine("fixture_stage=$($Matches[1])")
            }
            throw "unexpected receipt for $case"
        }
        if ($env:GH_TOKEN -or $env:ACTIONS_RUNTIME_TOKEN -or $env:FIXTURE_PRIVATE) { throw 'environment leaked' }
        [Console]::WriteLine("entry_fixture=$case passed")
    }
    Check-Entry 'missing' 'script=unconfirmed desktop_probe_failed'
    Copy-Item .github/desktop/unsigned-probe.ps1 $entry
    $env:GITHUB_EVENT_NAME='pull_request'
    Check-Entry 'context' 'script=entered probe=context result=none created=no cleanup=not-created desktop_probe_failed'
    $env:GITHUB_EVENT_NAME='workflow_dispatch'
    [IO.File]::WriteAllText((Join-Path $scripts 'compatibility.ps1'),'Write-Host "sensitive"; throw "sensitive"')
    Check-Entry 'session' 'script=entered probe=session result=none created=no cleanup=not-created desktop_probe_failed'
    if ([Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT) {
        foreach ($name in 'fixture-directory.ps1','fixture-python.ps1') { Copy-Item ".github/desktop/$name" $scripts }
        [IO.File]::WriteAllText((Join-Path $scripts 'compatibility.ps1'), 'function Initialize-AxiomConsole {}')
        Add-Type 'public static class AxiomConsole { public static bool Ready(){return true;} }'
        if ($LiveRuntime) {
            foreach ($name in 'windows-work-root.ps1','workspace-access.ps1','unsigned_probe.py','worker.py',
                     'make_worker.py','Run-Axiom-SDK.cmd.in','endpoint.ps1') { Copy-Item ".github/desktop/$name" $scripts }
            Copy-Item "$PSScriptRoot/unsigned-probe-recipient.ps1" (Join-Path $scripts 'identity.ps1')
            Check-Entry 'real-runtime' ('script=entered workspace=created runtime=downloaded hash=verified runtime=extracted version=verified ' +
                'request=packed launcher=ready endpoint=calling endpoint=started principal=unknown response=complete probe=complete result=zero created=yes cleanup=removed') 0
            if (Test-Path -LiteralPath "$temp/test-ticket") { throw 'ticket leak' }
        } else {
            # Redirect only the isolated test runtime lookup to an empty fixture.
            [IO.File]::WriteAllText((Join-Path $scripts 'identity.ps1'), '# no scheduler')
            Copy-Item .github/desktop/windows-work-root.ps1 (Join-Path $scripts 'real-root.ps1')
            [IO.File]::WriteAllText((Join-Path $scripts 'windows-work-root.ps1'), @'
param($action)
& "$PSScriptRoot/real-root.ps1" $action
if ($action -eq 'create') { $env:SystemRoot = $env:ProgramData }
'@)
            Check-Entry 'download' 'script=entered workspace=created probe=python-download result=none created=yes cleanup=removed desktop_probe_failed'
            $env:SystemRoot=$before['SystemRoot']
        }
        if (Get-ChildItem -Force -Path "$temp/AxiomUI-*") { throw 'workspace leak' }
        [Console]::WriteLine('entry_fixture=workspace-absent')
    } elseif ($LiveRuntime) { throw 'Windows required' }
    [IO.File]::WriteAllText($entry, 'param($receipt) $receipt.Entered=$true; "sensitive"; exit 0')
    Check-Entry 'no-receipt' 'desktop_probe_failed'
    [IO.File]::WriteAllText($entry, 'param($receipt) $receipt.Entered=$receipt.Verified=$true; exit 1')
    Check-Entry 'nonzero' 'desktop_probe_failed'
    [IO.File]::WriteAllText($entry, 'param($receipt) $receipt.Entered=$receipt.Verified=$true; exit 0')
    Check-Entry 'verified' '' 0
} finally {
    foreach ($key in $before.Keys) { [Environment]::SetEnvironmentVariable($key,$before[$key],'Process') }
    Remove-Item -LiteralPath $temp -Force -Recurse
}
