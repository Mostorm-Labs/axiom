# Insert the read-only checks from desktop-entry.ps1 before launching the probe.
param([ValidateSet('current','legacy')][string]$Case)
$ErrorActionPreference = 'Stop'
$phase = 10
try {
    $env:ProgramData = Split-Path -Parent $PSScriptRoot
    if ((Split-Path -Leaf $env:ProgramData) -cnotmatch '^AxiomFixture-[a-f0-9]{32}$' -or
        [Security.Principal.WindowsIdentity]::GetCurrent().User.Value -cne $env:FIXTURE_ID -or
        ([Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)) { exit 10 }
    . "$PSScriptRoot\endpoint.ps1"
    $phase = 11
    # PACKET_CHECKS
    try {
        # The real launcher was authenticated above. Only run a constant exit
        # code in the same directory, never the SDK, compiler or UI.
        $phase = 18
        & "$env:SystemRoot\System32\cmd.exe" /d /c .\probe.cmd
        if ($LASTEXITCODE -ne 37) { exit 18 }
    } finally { Pop-Location }
    $phase = 19
    $copy = Join-Path $env:TEMP "$Case.zip"
    [IO.File]::Copy("$dir\request.zip",$copy,$false)
    if ((Get-FileHash -LiteralPath $copy).Hash -cne $ticket.packet) { exit 19 }
    [IO.Compression.ZipFile]::ExtractToDirectory($copy,(Join-Path $env:TEMP $Case))
    $phase = 20
    foreach ($file in 'response.json','installed.json','unpacked.json','ui.xml') {
        $out = [IO.File]::Open("$dir\$file",'Open','ReadWrite','None')
        try {
            if ($out.ReadByte() -ne -1) { exit 20 }
            $out.Write([Text.Encoding]::ASCII.GetBytes('ok'),0,2)
        } finally { $out.Dispose() }
    }
    $phase = 21
    if ($Case -ceq 'current') {
        try { $null = [IO.File]::ReadAllText("$dir\private.fixture"); exit 21 }
        catch { if ($_.Exception.GetBaseException() -isnot [UnauthorizedAccessException]) { exit 21 } }
    }
    exit 0
} catch { exit $phase }
