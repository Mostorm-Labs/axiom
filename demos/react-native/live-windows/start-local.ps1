[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$DemoExe,
    [Parameter(Mandatory)][string]$NodeExe,
    [Parameter(Mandatory)][string]$McpEntry,
    [Parameter(Mandatory)][string]$CodexExe,
    [Parameter(Mandatory)][string]$ProfileDirectory,
    [ValidateRange(1,65534)][int]$Port = 4187,
    [ValidateRange(1,65535)][int]$McpPort = ($Port + 1),
    [ValidateRange(200,1000)][int]$SlowDrawDelayMs,
    [switch]$Check
)

$ErrorActionPreference = 'Stop'
$demo = (Resolve-Path -LiteralPath $DemoExe).Path
$node = (Resolve-Path -LiteralPath $NodeExe).Path
$entry = (Resolve-Path -LiteralPath $McpEntry).Path
$codex = (Resolve-Path -LiteralPath $CodexExe).Path
$profilePath = [System.IO.Path]::GetFullPath($ProfileDirectory)
$profileFolder = New-Item -ItemType Directory -Path $profilePath -Force
if (($profileFolder.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
    $profilePath.TrimEnd('\') -eq (Join-Path $env:USERPROFILE '.codex')) {
    throw 'Use a dedicated Codex profile directory.'
}
$workspace = (New-Item -ItemType Directory -Path (Join-Path $profilePath 'demo-workspace') -Force).FullName
$configPath = Join-Path $profilePath 'config.toml'
$marker = '# Axiom RNW local Live profile'
if ((Test-Path -LiteralPath $configPath) -and (Get-Content -LiteralPath $configPath -TotalCount 1) -ne $marker) {
    throw 'This Codex profile already has unrelated settings.'
}

if ($McpPort -eq $Port) { throw 'The Live and MCP listeners require distinct loopback ports.' }
$tools = @('live_targets', 'live_sessions', 'live_select', 'live_read', 'live_patch', 'live_patch_atomic', 'live_screenshot')
$slowToolTimeout = ''
$slowServerArgument = ''
if ($PSBoundParameters.ContainsKey('SlowDrawDelayMs')) {
    $tools += @('live_draw_slow', 'live_draw_progress', 'live_draw_cancel')
    $slowToolTimeout = 'tool_timeout_sec = 720'
    $slowServerArgument = ' {0}' -f $SlowDrawDelayMs
}
$toolArray = ($tools | ForEach-Object { '"{0}"' -f $_ }) -join ', '
$config = @"
$marker
approval_policy = "on-request"
sandbox_mode = "read-only"
cli_auth_credentials_store = "file"

[shell_environment_policy]
inherit = "none"

[mcp_servers.axiom]
url = "http://127.0.0.1:${McpPort}/mcp"
bearer_token_env_var = "AXIOM_RNW_MCP_TOKEN"
required = true
enabled_tools = [$toolArray]
default_tools_approval_mode = "approve"
$slowToolTimeout
"@
[IO.File]::WriteAllText($configPath, $config, [Text.UTF8Encoding]::new($false))

$oldEnvironment = @{}
foreach ($name in @('CODEX_HOME', 'AXIOM_LIVE_TOKEN', 'AXIOM_RNW_LIVE_PORT', 'AXIOM_RNW_MCP_TOKEN', 'AXIOM_RNW_DRAW_PROGRESS')) {
    $oldEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
}
function New-LocalCredential {
    $random = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $bytes = New-Object byte[] 32; $random.GetBytes($bytes) } finally { $random.Dispose() }
    [BitConverter]::ToString($bytes).Replace('-', '').ToLowerInvariant()
}
try {
    $env:CODEX_HOME = $profilePath
    & $codex login status
    if ($LASTEXITCODE -ne 0) { throw 'Sign into Codex in this dedicated profile, then start the demo.' }
    & $codex mcp get axiom | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Codex could not load the Axiom MCP configuration.' }
    if ($Check) { return }

    foreach ($candidatePort in @($Port, $McpPort)) {
        $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $candidatePort)
        try { $listener.Start() } finally { $listener.Stop() }
    }
    $mcpCredential = New-LocalCredential
    $env:AXIOM_LIVE_TOKEN = New-LocalCredential
    $env:AXIOM_RNW_MCP_TOKEN = $mcpCredential
    $env:AXIOM_RNW_DRAW_PROGRESS = if ($slowServerArgument) { Join-Path $profilePath ('draw-progress-{0}.json' -f [Guid]::NewGuid().ToString('N')) } else { $null }
    $progressFile = $env:AXIOM_RNW_DRAW_PROGRESS
    $mcpLog = Join-Path $profilePath 'local-mcp.out.log'
    $server = Start-Process -FilePath $node -ArgumentList ('"{0}" {1} {2}{3}' -f $entry, $Port, $McpPort, $slowServerArgument) -WorkingDirectory (Split-Path $entry) `
        -RedirectStandardOutput $mcpLog -RedirectStandardError (Join-Path $profilePath 'local-mcp.err.log') -WindowStyle Hidden -PassThru
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ((Get-Content -LiteralPath $mcpLog -Raw -ErrorAction SilentlyContinue) -notlike '*Axiom RNW local Live ready.*') {
        if ($server.HasExited -or $clock.Elapsed.TotalSeconds -gt 20) {
            if (!$server.HasExited) { $server.Kill() }
            throw 'Axiom MCP did not become ready. Check local-mcp.err.log in the dedicated profile.'
        }
        Start-Sleep -Milliseconds 100
    }
    $env:AXIOM_RNW_MCP_TOKEN = $null
    $env:AXIOM_RNW_LIVE_PORT = [string]$Port
    try {
        $demoProcess = Start-Process -FilePath $demo -WorkingDirectory (Split-Path $demo) -PassThru
        $env:AXIOM_LIVE_TOKEN = $null
        $env:AXIOM_RNW_LIVE_PORT = $null
        $env:AXIOM_RNW_DRAW_PROGRESS = $null
        $env:AXIOM_RNW_MCP_TOKEN = $mcpCredential
        $clientProcess = Start-Process -FilePath $codex -WorkingDirectory $workspace `
            -ArgumentList '--no-daemon --model gpt-6.3-astra -c model_reasoning_effort=medium' -PassThru
    } catch {
        if (!$server.HasExited) { $server.Kill() }
        if ($demoProcess -and !$demoProcess.HasExited) { $demoProcess.CloseMainWindow() | Out-Null }
        throw
    }
    [pscustomobject]@{DemoPid=$demoProcess.Id; CodexPid=$clientProcess.Id; McpPid=$server.Id; Port=$Port; McpPort=$McpPort; ProgressFile=$progressFile}
} finally {
    foreach ($name in $oldEnvironment.Keys) { [Environment]::SetEnvironmentVariable($name, $oldEnvironment[$name], 'Process') }
}
