param(
    [int]$ProcessId,
    [string]$RuntimePath,
    [Parameter(Mandatory)][int]$SessionId,
    [string]$Operation
)

$ErrorActionPreference = 'Stop'
$blocker = Get-Process -Name AxiomRNPhysical,AxiomAnnotation -ErrorAction SilentlyContinue |
    Where-Object { $_.SessionId -eq $SessionId -and $_.Id -ne $ProcessId } | Select-Object -First 1
if ($blocker) {
    Write-Error "Axiom Demo or annotation is already running in session $SessionId (PID $($blocker.Id)). Resolve that session before requesting $Operation."
    exit 1
}
exit 0
