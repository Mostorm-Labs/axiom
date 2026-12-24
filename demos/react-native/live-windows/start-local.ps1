[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$DemoExe,
    [Parameter(Mandatory)][string]$NodeExe,
    [Parameter(Mandatory)][string]$McpEntry,
    [Parameter(Mandatory)][string]$CodexExe,
    [Parameter(Mandatory)][string]$ProfileDirectory,
    [ValidateRange(1,65535)][int]$Port = 4187,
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

function Quote-Toml([string]$Value) { ConvertTo-Json -InputObject $Value -Compress }
$origin = 'http://axiom-rnw.invalid'
$config = @"
$marker
approval_policy = "on-request"
sandbox_mode = "read-only"
cli_auth_credentials_store = "file"

[shell_environment_policy]
inherit = "none"

[mcp_servers.axiom]
command = $(Quote-Toml $node)
args = [$(Quote-Toml $entry), "--live-port", "$Port", "--live-origin", "$origin"]
env_vars = ["AXIOM_LIVE_TOKEN"]
env = { AXIOM_RNW_LIVE_PROOF = "1" }
required = true
enabled_tools = ["live_targets", "live_sessions", "live_select", "live_read", "live_patch", "live_patch_atomic", "live_screenshot"]
default_tools_approval_mode = "approve"
"@
[IO.File]::WriteAllText($configPath, $config, [Text.UTF8Encoding]::new($false))

$oldEnvironment = @{}
foreach ($name in @('CODEX_HOME', 'AXIOM_LIVE_TOKEN', 'AXIOM_RNW_LIVE_PORT')) {
    $oldEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
}
try {
    $env:CODEX_HOME = $profilePath
    & $codex login status
    if ($LASTEXITCODE -ne 0) { throw 'Sign into Codex in this dedicated profile, then start the demo.' }
    & $codex mcp get axiom | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Codex could not load the Axiom MCP configuration.' }
    if ($Check) { return }

    $listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $Port)
    try { $listener.Start() } finally { $listener.Stop() }
    $random = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $bytes = New-Object byte[] 32; $random.GetBytes($bytes) } finally { $random.Dispose() }
    $env:AXIOM_LIVE_TOKEN = [BitConverter]::ToString($bytes).Replace('-', '').ToLowerInvariant()
    $env:AXIOM_RNW_LIVE_PORT = [string]$Port
    $demoProcess = Start-Process -FilePath $demo -WorkingDirectory (Split-Path $demo) -PassThru
    $clientProcess = Start-Process -FilePath $codex -WorkingDirectory $workspace -ArgumentList '--no-daemon' -PassThru
    [pscustomobject]@{DemoPid=$demoProcess.Id; CodexPid=$clientProcess.Id; Port=$Port}
} finally {
    foreach ($name in $oldEnvironment.Keys) { [Environment]::SetEnvironmentVariable($name, $oldEnvironment[$name], 'Process') }
}
