# Fixed child under the disposable ordinary account. No task or service access.
$ErrorActionPreference = 'Stop'
$phase = 101
try {
    $caller = [Security.Principal.WindowsIdentity]::GetCurrent()
    if ($caller.User.Value -cne $env:FIXTURE_ID -or
        ([Security.Principal.WindowsPrincipal]::new($caller)).IsInRole(
            [Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'principal' }
    $env:FIXTURE_SESSION = [string](Get-Process -Id $PID).SessionId
    if ($env:FIXTURE_SESSION -eq '1' -and [Environment]::UserInteractive) {
        [Console]::WriteLine('FIXTURE/interactive')
    } else { [Console]::WriteLine('FIXTURE/headless') }
    $phase = 102
    if ($env:FIXTURE_PACKET -cnotmatch '^[0-9a-f]{32}$') { throw 'invalid packet' }
    $dir = Join-Path $env:ProgramData ('AxiomUI-' + $env:FIXTURE_PACKET)
    if ((Get-FileHash -LiteralPath "$dir\Run.cmd").Hash -cne $env:FIXTURE_LAUNCHER -or
        (Get-FileHash -LiteralPath "$dir\request.zip").Hash -cne $env:FIXTURE_SHA) { throw 'digest' }
    $phase = 103
    Push-Location -LiteralPath $dir
    try {
        $phase = 104
        & "$env:SystemRoot\System32\cmd.exe" /d /c .\Run.cmd
        $code = $LASTEXITCODE
    } finally { Pop-Location }
    $phase = 105
    # Separate a missing first receipt from an inability to write this particular file.
    $f = [IO.File]::Open("$dir\response.json",'Open','ReadWrite','None')
    try {
        $size = $f.Length
        $f.Position = $size
        $f.WriteByte(32)
        $f.SetLength($size)
    } finally { $f.Dispose() }
    [Console]::WriteLine('FIXTURE/writable')
    exit $code
} catch { exit $phase }
