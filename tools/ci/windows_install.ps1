# Wait for the complete VS Installer process tree before probing vcvars again.
param([Parameter(Mandatory)][string]$Installation)
$ErrorActionPreference = 'Stop'
$installer = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\setup.exe'
$arguments = @(
    'modify', '--installPath', ('"{0}"' -f $Installation),
    '--add', 'Microsoft.VisualStudio.Component.VC.14.51.x86.x64',
    '--add', 'Microsoft.VisualStudio.Component.Windows11SDK.26100',
    '--quiet', '--norestart'
)
$p = Start-Process -FilePath $installer -ArgumentList $arguments -PassThru -Wait
if ($p.ExitCode -notin 0, 3010) { throw "VS installer failed with exit $($p.ExitCode)" }
