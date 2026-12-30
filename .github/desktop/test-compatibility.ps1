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
# Missing managed certificate must fail before any signing action.
& {
    function Get-Item { throw 'missing fixture' }
    $failed = $false
    try { $null = Get-RxLeaf } catch { $failed = $true }
    Assert-Check $failed
}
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
    public static int Polls;
    public static int State() {
        Polls++;
        if (Scenario == "unknown") return -1;
        if (Scenario == "locked" || (Scenario == "later" && Polls < 3)) return 0;
        return 1;
    }
    public static bool Ready() { return Scenario != "locked"; }
    public static string Field(int kind) {
        if (Scenario == "query") throw new System.Exception("PRIVATE_DATA");
        if (kind == 7) return Scenario == "foreign" ? "other" : System.Environment.GetEnvironmentVariable("COMPUTERNAME");
        return Scenario == "missing" ? null : "PRIVATE_DATA";
    }
}
'@
    function Start-Sleep($Seconds) { Assert-Check ($Seconds -eq 2) }
    foreach ($case in 'valid','later','locked','unknown') {
        [AxiomConsole]::Scenario = $case
        [AxiomConsole]::Polls = 0
        Assert-Check ((Wait-AxiomConsole) -eq ($case -in 'valid','later'))
        Assert-Check ([AxiomConsole]::Polls -eq @{valid=1;later=3;locked=31;unknown=1}[$case])
    }
    function Resolve-SessionUser { 'PRIVATE_DATA' }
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
    $item = [pscustomobject]@{Attributes=0;PSIsContainer=$false;Length=1;FullName='synthetic'}
    Assert-Check (Test-RxPath $item)
    Assert-Check (!(Test-RxPath $item $true))
    $item.Length = 0
    Assert-Check (!(Test-RxPath $item))
    $item.PSIsContainer = $true
    Assert-Check (Test-RxPath $item $true)
    $item.Attributes = [IO.FileAttributes]::ReparsePoint
    Assert-Check (!(Test-RxPath $item $true))
    $item.Attributes = 0
    $item.PSIsContainer = $false
    $item.Length = 1
    # Real hashes over inert synthetic files, never execute the fixtures.
    $sandbox = New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString('N')))
    try {
        $names = 'AutoSign.bat','signtool.exe','cer.cer'
        foreach ($name in $names) {
            [IO.File]::WriteAllText((Join-Path $sandbox.FullName $name),$name)
        }
        $snapshot = Get-ToolSnapshot $sandbox.FullName
        $stage = $sandbox.CreateSubdirectory('private')
        Copy-SessionTools $sandbox.FullName $stage.FullName $snapshot
        Assert-Check ((Get-ToolSnapshot $stage.FullName) -ceq $snapshot)
        foreach ($name in $names) {
            $path = Join-Path $sandbox.FullName $name
            [IO.File]::AppendAllText($path,'changed')
            $failed = $false
            try { Copy-SessionTools $sandbox.FullName $stage.FullName $snapshot }
            catch { $failed = $_.Exception.Message -eq 'Installed tools changed' }
            Assert-Check $failed
            [IO.File]::WriteAllText($path,$name)
            $copy = Join-Path $stage.FullName $name
            [IO.File]::AppendAllText($copy,'changed')
            Assert-Check ((Get-ToolSnapshot $stage.FullName) -cne $snapshot)
            [IO.File]::WriteAllText($copy,$name)
        }
    } finally {
        $sandbox.Delete($true)
    }
    $null = Measure-Check 'dependent' { throw 'PRIVATE_DATA' } -enabled $false 6>$null
    Assert-Check ($lines[-1].Contains('NOT RUN'))
    Assert-Check (!(Measure-Check 'unexpected' { 'PRIVATE_DATA' }))
    Assert-Check (!(Measure-Check 'exception' { throw 'PRIVATE_DATA' }))
    Assert-Check (!(($lines -join ' ') -match 'PRIVATE_DATA'))
}
