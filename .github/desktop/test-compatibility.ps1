# Synthetic data only. Suitable for a non-Windows PowerShell host.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compatibility.ps1"
function Assert-Check([bool]$condition) {
    if (!$condition) { throw 'Compatibility assertion failed' }
}
Assert-Check ((Resolve-AxiomSetting '' '' { 'fallback' }) -eq 'fallback')
foreach ($pair in @(@('a',''),@('','a'),@('a','A'))) {
    Assert-Check ((Resolve-AxiomSetting $pair[0] $pair[1] { throw 'Unexpected fallback' }) -eq 'a')
}
$failed = $false
try { $null = Resolve-AxiomSetting 'a' 'b' { 'fallback' } } catch { $failed = $true }
Assert-Check $failed
$leaf = [pscustomobject]@{
    RawData = [byte[]](1,2,3)
    NotBefore = (Get-Date).AddDays(-1)
    NotAfter = (Get-Date).AddDays(1)
    Extensions = @([pscustomobject]@{
        Oid = @{Value='2.5.29.37'}
        EnhancedKeyUsages = @([pscustomobject]@{Value='1.3.6.1.5.5.7.3.3'})
    })
}
$pin = Get-LeafDigest $leaf
Assert-Check ($pin.Length -eq 64)
Assert-Check (Test-AxiomLeaf $leaf $pin)
Assert-Check (!(Test-AxiomLeaf $leaf 'wrong'))
$leaf.NotAfter = (Get-Date).AddMinutes(-1)
Assert-Check (!(Test-AxiomLeaf $leaf $pin))
$leaf.NotAfter = (Get-Date).AddDays(1)
$leaf.Extensions = @()
Assert-Check (!(Test-AxiomLeaf $leaf $pin))
Assert-Check (!(Test-RxPath ([pscustomobject]@{Attributes=[IO.FileAttributes]::ReparsePoint})))

# Use the actual relative launch arguments, which never carried the packet ID.
$dispatch = Get-Content -LiteralPath "$PSScriptRoot/dispatch.ps1" -Raw
$arguments = [regex]::Match($dispatch, "action.Arguments = '([^']+)'").Groups[1].Value
Assert-Check ($arguments -eq '/d /c .\Run.cmd' -and $arguments -notlike '*AxiomUI-*Run.cmd*')
$task = [pscustomobject]@{
    Name = 'AxiomUI-' + ('a' * 32)
    State = 4
    Arguments = $arguments
    Instances = 1
}
$task | Add-Member ScriptMethod GetInstances { param($flags) [pscustomobject]@{Count=$this.Instances} }
$folder = [pscustomobject]@{Tasks=@($task)}
$folder | Add-Member ScriptMethod GetTasks { param($flags) return ,$this.Tasks }
Assert-Check (!(Test-AxiomTasksIdle $folder))
$task.Instances = 0
foreach ($state in 0,2,4) {
    $task.State = $state
    Assert-Check (!(Test-AxiomTasksIdle $folder))
}
$task.State = 3
Assert-Check (Test-AxiomTasksIdle $folder)
$task.Instances = 1
Assert-Check (!(Test-AxiomTasksIdle $folder))
$folder.Tasks = @([pscustomobject]@{Name='Unrelated';State=4})
Assert-Check (Test-AxiomTasksIdle $folder)
$folder.Tasks = $null
Assert-Check (!(Test-AxiomTasksIdle $folder))
$folder.Tasks = @()
Assert-Check (Test-AxiomTasksIdle $folder)
foreach ($path in 'C:\temp\axui-1-2-3\payload\py\python.exe',
                  'C:\temp\axui-1-2-3\payload\unpacked-demo\axiom_example.exe',
                  'C:\temp\axui-1-2-3\axiom-dll-consumer-abc\build\axiom_example.exe','') {
    Assert-Check (!(Test-AxiomWorkersIdle @([pscustomobject]@{ExecutablePath=$path})))
}
Assert-Check (Test-AxiomWorkersIdle @([pscustomobject]@{ExecutablePath='C:\Other\python.exe'}))
Assert-Check (Test-AxiomWorkersIdle @())
