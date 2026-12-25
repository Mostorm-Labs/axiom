[CmdletBinding()]
param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$WithAnnotation
)

$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    # RN CLI silently drops the Windows commands if loading RNW's dependency config fails.
    node -e "require('@react-native-windows/find-dotnet-tools').findPowerShell()"
    if ($LASTEXITCODE) { throw 'RNW CLI requires PowerShell 7. Prepare the locked npm dependencies and make pwsh.exe available before building.' }
    node node_modules/react-native/cli.js autolink-windows --no-telemetry
    if ($LASTEXITCODE) { throw 'RNW autolink failed' }

    $targets = if ($WithAnnotation) { 'AxiomDesktopAnnotation.targets' } else { 'AxiomDemo.targets' }
    $demoTargets = (Resolve-Path $targets).Path
    $options = @(
        '/restore', '/t:AxiomRNPhysical', "/p:Configuration=$Configuration", '/p:Platform=x64',
        '/p:PlatformToolset=v145', '/p:PlatformToolsetVersion=145',
        '/p:WindowsTargetPlatformVersion=10.0.26100.0', '/p:AppxBundle=Never',
        "/p:ForceImportAfterCppTargets=$demoTargets", '/m:2', '/nr:false', '/v:minimal'
    )
    MSBuild windows/AxiomRNPhysical.sln @options
    if ($LASTEXITCODE) { throw 'RNW build failed' }
} finally {
    Pop-Location
}
