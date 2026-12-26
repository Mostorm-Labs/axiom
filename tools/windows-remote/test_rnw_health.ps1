param(
    [Parameter(Mandatory)][int]$ProcessId,
    [Parameter(Mandatory)][string]$RuntimePath,
    [Parameter(Mandatory)][int]$SessionId
)

$ErrorActionPreference = 'Stop'
$entry = Join-Path $RuntimePath 'AxiomRNPhysical.exe'
$runtime = Join-Path $RuntimePath 'axiom.dll'
$end = [DateTime]::UtcNow.AddSeconds(20)
do {
    try {
        $process = Get-Process -Id $ProcessId
        if ($process.Path -ne $entry -or $process.SessionId -ne $SessionId) { exit 1 }
        if ($process.MainWindowHandle -and $process.Responding -and
            @($process.Modules | Where-Object FileName -EQ $runtime).Count -eq 1) {
            exit 0
        }
    } catch [Microsoft.PowerShell.Commands.ProcessCommandException] {
        exit 1
    }
    Start-Sleep -Milliseconds 250
} while ([DateTime]::UtcNow -lt $end)
Write-Error 'The packaged RNW window did not respond with its own Axiom runtime loaded.'
exit 1
