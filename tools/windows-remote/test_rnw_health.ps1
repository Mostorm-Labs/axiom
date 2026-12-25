param(
    [Parameter(Mandatory)][int]$ProcessId,
    [Parameter(Mandatory)][string]$RuntimePath,
    [Parameter(Mandatory)][int]$SessionId
)

$ErrorActionPreference = 'Stop'
$entry = Join-Path $RuntimePath 'AxiomRNPhysical.exe'
$runtime = Join-Path $RuntimePath 'axiom.dll'
$clock = [Diagnostics.Stopwatch]::StartNew()
$maximumWaitMilliseconds = 20000
$requiredReadyMilliseconds = 5000
$processStart = $null
$readySince = $null
$previousWindow = [IntPtr]::Zero

do {
    $process = $null
    try {
        $process = Get-Process -Id $ProcessId
        if ($process.HasExited -or $process.Path -ne $entry -or $process.SessionId -ne $SessionId) { exit 1 }
        $started = $process.StartTime.ToUniversalTime()
        if ($processStart -and $processStart -ne $started) { exit 1 }
        $processStart = $started

        $window = $process.MainWindowHandle
        $ready = $window -ne [IntPtr]::Zero -and $process.Responding -and
            @($process.Modules | Where-Object FileName -EQ $runtime).Count -eq 1
        $now = $clock.ElapsedMilliseconds
        if (!$ready) {
            $readySince = $null
        } elseif ($null -eq $readySince -or $window -ne $previousWindow) {
            $readySince = $now
        } elseif ($now - $readySince -ge $requiredReadyMilliseconds) {
            if ($process.HasExited -or $now -ge $maximumWaitMilliseconds) { exit 1 }
            exit 0
        }
        $previousWindow = $window
    } catch [Microsoft.PowerShell.Commands.ProcessCommandException] {
        exit 1
    } catch [System.InvalidOperationException] {
        exit 1
    } finally {
        if ($process) { $process.Dispose() }
    }
    Start-Sleep -Milliseconds 250
} while ($clock.ElapsedMilliseconds -lt $maximumWaitMilliseconds)
Write-Error 'The packaged RNW window did not stay responsive with its own Axiom runtime loaded.'
exit 1
