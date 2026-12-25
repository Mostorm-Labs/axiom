[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$WithAnnotation,
    [switch]$WithCodex,
    [switch]$Offline
)

$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    node test-english.cjs
    if ($LASTEXITCODE) { throw 'Windows Demo language check failed' }
    # RN CLI silently drops the Windows commands if loading RNW's dependency config fails.
    node -e "require('@react-native-windows/find-dotnet-tools').findPowerShell()"
    if ($LASTEXITCODE) { throw 'RNW CLI requires PowerShell 7. Prepare the locked npm dependencies and make pwsh.exe available before building.' }
    node node_modules/react-native/cli.js autolink-windows --no-telemetry
    if ($LASTEXITCODE) { throw 'RNW autolink failed' }

    $targets = if ($WithAnnotation) { 'AxiomDesktopAnnotation.targets' } else { 'AxiomDemo.targets' }
    $demoTargets = (Resolve-Path $targets).Path
    $physicalHost = (node -p "require('fs').realpathSync.native(process.cwd())")
    if ($LASTEXITCODE) { throw 'Could not resolve the Windows Demo directory' }
    $options = @(
        '/restore', '/t:AxiomRNPhysical', "/p:Configuration=$Configuration", '/p:Platform=x64',
        '/p:PlatformToolset=v145', '/p:PlatformToolsetVersion=145',
        '/p:WindowsTargetPlatformVersion=10.0.26100.0', '/p:AppxBundle=Never',
        "/p:ForceImportAfterCppTargets=$demoTargets", "/p:BundleCommandWorkingDir=$physicalHost",
        '/p:BundleCliCommand=node node_modules/react-native/cli.js bundle', '/m:2', '/nr:false', '/v:minimal'
    )
    MSBuild windows/AxiomRNPhysical.sln @options
    if ($LASTEXITCODE) { throw 'RNW build failed' }
    if ($WithCodex) {
        $output = Join-Path $physicalHost "windows\x64\$Configuration\CodexLive"
        $prepare = Join-Path $physicalHost '..\..\live-windows\prepare-local-mcp.py'
        $arguments = @($prepare, $output, '--bundle-node')
        if ($Offline) { $arguments += '--offline' }
        python @arguments
        if ($LASTEXITCODE) { throw 'Codex Live staging failed' }
        foreach ($file in 'node.exe','dist\rnw-http.mjs','dist\rnw-prompt-stdio.mjs','dist\live-rpc.js','dist\live-stdio.js',
                         'dist\slow-draw.mjs','dist\draw-landing.mjs','node_modules\@modelcontextprotocol\sdk\package.json','node_modules\zod\package.json') {
            if (!(Test-Path -LiteralPath (Join-Path $output $file) -PathType Leaf)) { throw "Missing Codex Live file: $file" }
        }
    }
} finally {
    Pop-Location
}
