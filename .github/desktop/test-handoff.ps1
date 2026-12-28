# Exercise dispatch control flow with synthetic objects only. No scheduler or UI.
$ErrorActionPreference = 'Stop'
$text = Get-Content "$PSScriptRoot/dispatch.ps1" -Raw
$start = $text.IndexOf("Trace-Handoff 'register'")
if ($start -lt 0) { throw 'Registration boundary missing' }
$body = $text.Substring($start).Replace('& "$PSScriptRoot\receive.ps1"', 'Confirm-Fixture')
$body = $body.Replace('UtcNow.AddMinutes(23)', 'UtcNow.AddMinutes(-1)')
$expired = [scriptblock]::Create($body)
$normal = [scriptblock]::Create($body.Replace('UtcNow.AddMinutes(-1)', 'UtcNow.AddMinutes(23)'))
function Trace-Handoff($phase) { [void]$events.Add($phase) }
function Remove-AxiomTask { [void]$events.Add('removed') }
function Confirm-Fixture { [void]$events.Add('verified') }
function Start-Sleep($Seconds) {}
$ui = @{Value='fixture'}
$mock = [pscustomobject]@{Definition=@{Principal=@{LogonType=3;RunLevel=0};Triggers=@()}}
$mock | Add-Member ScriptMethod RunEx {
    if ($case -eq 'start') { throw [UnauthorizedAccessException]::new() }
    return $true
}
$folder = [pscustomobject]@{}
$folder | Add-Member ScriptMethod RegisterTaskDefinition {
    if ($case -eq 'register') { throw [UnauthorizedAccessException]::new() }
    return $mock
}
$folder | Add-Member ScriptMethod GetTask { @{State=3;LastTaskResult=0} }
foreach ($case in 'register','start','timeout','success') {
    $events = [Collections.ArrayList]::new()
    $errorKind = 'none'
    try {
        if ($case -eq 'timeout') { & $expired | Out-Null } else { & $normal | Out-Null }
    } catch {
        if ($_.Exception.GetBaseException() -is [UnauthorizedAccessException]) { $errorKind = 'denied' }
        elseif ($_.Exception.Message -eq 'Desktop execution timed out') { $errorKind = 'timeout' }
        else { throw }
    }
    $expected = @{
        register='denied:register'
        start='denied:register registered-policy start remove-task removed'
        timeout='timeout:register registered-policy start wait remove-task removed'
        success='none:register registered-policy start wait result receipt verified remove-task removed'
    }
    if ("${errorKind}:$events" -cne $expected[$case]) { throw "Unexpected $case handoff sequence" }
}
