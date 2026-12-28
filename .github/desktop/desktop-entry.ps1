# Installed once under the protected AxiomDesktopV1 directory. No command parameters.
$ErrorActionPreference = 'Stop'
try {
    if ($args.Count -or ![Environment]::UserInteractive -or (Get-Process -Id $PID).SessionId -ne 1 -or
        ([Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Wrong session' }
    . "$PSScriptRoot\endpoint.ps1"
    if ($PSScriptRoot -ine $endpointRoot) { throw 'Wrong installation' }
    Assert-EndpointPath $endpointRoot $true
    Assert-EndpointPath (Join-Path $endpointRoot 'inbox') $true
    Assert-EndpointPath $ticketPath $false
    $stream = [IO.File]::Open($ticketPath,'Open','Read','ReadWrite,Delete')
    try {
        if ($stream.Length -gt 512) { throw 'Oversized ticket' }
        $text = [IO.StreamReader]::new($stream).ReadToEnd()
    } finally { $stream.Dispose() }
    # Deployment probes never open a packet or launch a child process.
    if ($text -cmatch '\Acheck-([1-9][0-9]{5})\z') { exit ([int]$Matches[1]) }
    if ($text -cmatch '\Astop-[1-9][0-9]{5}\z') { Start-Sleep -Seconds 45; exit 1 }
    $ticket = Read-DesktopTicket $text ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds())
    $dir = Join-Path $env:ProgramData ('AxiomUI-' + $ticket.id)
    Assert-EndpointPath $dir $true
    foreach ($file in 'request.zip','Run.cmd','response.json') {
        Assert-EndpointPath (Join-Path $dir $file) $false
    }
    if ((Get-Item -LiteralPath "$dir\response.json").Length -ne 0 -or
        (Get-FileHash -LiteralPath "$dir\request.zip").Hash -cne $ticket.packet -or
        (Get-FileHash -LiteralPath "$dir\Run.cmd").Hash -cne $ticket.launcher) { throw 'Stale packet' }
    $template = [IO.File]::ReadAllText("$endpointRoot\Run-Axiom-SDK.cmd.in").Replace("`r`n","`n").Replace("`n","`r`n")
    $expected = $template.Replace('__RUN__',$ticket.run).Replace('__PACKET_ID__',$ticket.id).Replace('__PACKET_SHA__',$ticket.packet)
    if (![string]::Equals($expected,[IO.File]::ReadAllText("$dir\Run.cmd"),[StringComparison]::Ordinal)) {
        throw 'Unexpected launcher'
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead("$dir\request.zip")
    try {
        $entry = $zip.GetEntry('request.json')
        if (!$entry -or $entry.Length -gt 8192) { throw 'Invalid request' }
        $reader = [IO.StreamReader]::new($entry.Open())
        try { Assert-DesktopRequest $ticket ($reader.ReadToEnd() | ConvertFrom-Json) }
        finally { $reader.Dispose() }
    } finally { $zip.Dispose() }
    Push-Location -LiteralPath $dir
    try {
        & "$env:SystemRoot\System32\cmd.exe" /d /c .\Run.cmd
        $code = $LASTEXITCODE
    } finally { Pop-Location }
    exit $code
} catch { exit 1 }
