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

# Local fakes only. Never query a real desktop, ACL or service identity.
& {
    Add-Type -TypeDefinition @'
public static class AxiomConsole {
    public static string Scenario;
    public static bool Ready() { return Scenario != "locked"; }
    public static string Field(int kind) {
        if (Scenario == "query") throw new System.Exception("PRIVATE_DATA");
        if (kind == 7) return Scenario == "foreign" ? "other" : System.Environment.GetEnvironmentVariable("COMPUTERNAME");
        return Scenario == "missing" ? null : "PRIVATE_DATA";
    }
}
'@
    function Resolve-SessionUser { 'PRIVATE_DATA' }
    function Get-RxTrusted { "trusted" }
    function Get-Acl($LiteralPath,$ErrorAction) {
        if ($scenario -eq 'read') { throw 'PRIVATE_DATA' }
        if ($scenario -eq 'missing') { return }
        $acl = [pscustomobject]@{}
        $acl | Add-Member ScriptMethod GetOwner {
            if ($scenario -eq 'parse') { throw 'PRIVATE_DATA' }
            if ($scenario -eq 'owner') { return @{Value='PRIVATE_DATA'} }
            return @{Value='trusted'}
        }
        $acl | Add-Member ScriptMethod GetAccessRules {
            if ($scenario -eq 'unknown') { return }
            return [pscustomobject]@{
                IdentityReference=@{Value='PRIVATE_DATA'}
                FileSystemRights=if ($scenario -eq 'sibling') { 2 } else { [Security.AccessControl.FileSystemRights]::Write }
                AccessControlType='Allow'
                PropagationFlags=if ($scenario -in 'write','sibling') { 0 } else { 2 }
            }
        }
        return $acl
    }
    $scriptText = Get-Content "$PSScriptRoot/readiness.ps1" -Raw
    $definition = $scriptText.Substring($scriptText.IndexOf('function Measure-Check'))
    . ([scriptblock]::Create($definition.Substring(0,$definition.IndexOf('$tools = Measure'))))
    function Out-Host { process {} }
    function Out-File { process { [void]$lines.Add($_) } }
    $lines = [Collections.ArrayList]::new()
    $cases = @{
        query='SESSION_QUERY_FAILED'; locked='SESSION_CHANGED'; foreign='SESSION_NOT_LOCAL'
        missing='SESSION_EMPTY'; valid='SESSION_CONFIRMED'
    }
    $previous = $env:COMPUTERNAME
    try {
        $env:COMPUTERNAME = 'synthetic'
        foreach ($scenario in $cases.Keys) {
            [AxiomConsole]::Scenario = $scenario
            $state = @{}
            $ok = Measure-Check 'session' { Get-SessionStatus $state } -successCode 'SESSION_CONFIRMED'
            Assert-Check ($ok -eq ($scenario -eq 'valid'))
            Assert-Check ($lines[-1].Contains("[$($cases[$scenario])]"))
        }
    } finally { $env:COMPUTERNAME = $previous }
    $item = [pscustomobject]@{FullName='PRIVATE_DATA';Attributes=[IO.FileAttributes]::Directory}
    $cases = @{read='ACL_READ_FAILED';missing='ACL_UNKNOWN';parse='ACL_PARSE_FAILED';unknown='ACL_UNKNOWN';
               owner='ACL_PARSED';write='ACL_PARSED';safe='ACL_PARSED'}
    foreach ($scenario in $cases.Keys) {
        $decision = @{}
        $ok = Measure-Check 'snapshot' { Get-RxAclStatus $item $decision } -successCode 'ACL_PARSED'
        Assert-Check ($lines[-1].Contains("[$($cases[$scenario])]"))
        Assert-Check ($ok -eq ($cases[$scenario] -eq 'ACL_PARSED'))
        Assert-Check ((Test-RxPath $item) -eq ($scenario -eq 'safe'))
        if ($ok) {
            Assert-Check ($decision.ownerAllowed -eq ($scenario -ne 'owner'))
            Assert-Check ($decision.protected -eq ($scenario -ne 'write'))
        } else {
            $null = Measure-Check 'dependent' { throw 'PRIVATE_DATA' } -enabled $ok 6>$null
            Assert-Check ($lines[-1].Contains('NOT RUN'))
        }
    }
    $parent = [pscustomobject]@{FullName='C:\DevTools';Attributes=[IO.FileAttributes]::Directory}
    $scenario = 'sibling'
    Assert-Check (Test-RxPath $parent)
    Assert-Check (!(Test-RxPath $item))
    foreach ($scenario in 'write','owner','read') { Assert-Check (!(Test-RxPath $parent)) }
    $policy = $scriptText.Substring($scriptText.IndexOf('    $decision = @{}'))
    $policy = [scriptblock]::Create($policy.Substring(0,$policy.IndexOf('    $safe =')))
    $state = @{item=$item}
    $exists = $true
    $name = 'test'
    foreach ($scenario in 'read','owner','write','safe') {
        . $policy 6>$null
        Assert-Check (($trusted -and $protected) -eq ($scenario -eq 'safe'))
        if ($scenario -eq 'read') {
            Assert-Check ($lines[-2].Contains('NOT RUN') -and $lines[-1].Contains('NOT RUN'))
        }
        if ($scenario -eq 'owner') { Assert-Check ($lines[-2].Contains('[OWNER_UNTRUSTED]')) }
        if ($scenario -eq 'write') { Assert-Check ($lines[-1].Contains('[WRITE_UNPROTECTED]')) }
    }
    Assert-Check (!(Measure-Check 'unexpected' { 'PRIVATE_DATA' }))
    Assert-Check (!(Measure-Check 'exception' { throw 'PRIVATE_DATA' }))
    Assert-Check (!(($lines -join ' ') -match 'PRIVATE_DATA'))
}
