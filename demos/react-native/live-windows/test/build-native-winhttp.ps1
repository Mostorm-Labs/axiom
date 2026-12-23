[CmdletBinding()]
param(
  [string]$ClientFingerprint = '',
  [string]$ServerFingerprint = '',
  [int]$EchoPort = 0,
  [int]$DisconnectPort = 0,
  [int]$CancelPort = 0,
  [hashtable]$RejectPorts = @{}
)
$ErrorActionPreference = 'Stop'
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  throw 'Use an x64 Visual Studio developer environment with the Windows SDK.'
}
if ($EchoPort -eq 0 -and ($RejectPorts.Count -ne 0 -or $DisconnectPort -ne 0 -or $CancelPort -ne 0)) {
  throw 'Provide EchoPort and pre-provisioned fingerprints for integration fixtures.'
}
if ($EchoPort -ne 0 -and ($ClientFingerprint -cnotmatch '^[a-f0-9]{64}$' -or
    $ServerFingerprint -cnotmatch '^[a-f0-9]{64}$' -or $EchoPort -lt 1 -or $EchoPort -gt 65535)) {
  throw 'Supply pre-provisioned certificate fingerprints and a valid loopback echo port.'
}
$source = Join-Path $PSScriptRoot '..\..\hosts\windows\AxiomDemoLiveIdentity.cpp'
$test = Join-Path $PSScriptRoot 'native-winhttp.test.cpp'
$build = Join-Path ([IO.Path]::GetTempPath()) ('axiom-winhttp-test-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $build | Out-Null
try {
  Push-Location $build
  try {
    & cl.exe /nologo /std:c++17 /EHsc /W4 /WX $source $test /Fe:winhttp-test.exe /link crypt32.lib ncrypt.lib bcrypt.lib winhttp.lib advapi32.lib
    if ($LASTEXITCODE -ne 0) { throw 'WinHTTP test compilation failed.' }
    & .\winhttp-test.exe
    if ($LASTEXITCODE -ne 0) { throw 'Fail-closed startup check failed.' }
    if ($EchoPort -ne 0) {
      $oldProxy = $env:HTTPS_PROXY
      try {
        $env:HTTPS_PROXY = 'http://127.0.0.1:1'
        & .\winhttp-test.exe --echo $ClientFingerprint $ServerFingerprint $EchoPort
        if ($LASTEXITCODE -ne 0) { throw 'Loopback echo/cancel/callback check failed.' }
      } finally { $env:HTTPS_PROXY = $oldProxy }
      foreach ($name in $RejectPorts.Keys) {
        if ($name -notin @('Redirect','Handshake','Untrusted','WrongPeer')) { throw 'Unknown reject scenario.' }
        $port = [int]$RejectPorts[$name]
        if ($port -lt 1 -or $port -gt 65535) { throw 'Invalid reject fixture port.' }
        & .\winhttp-test.exe --expect-fail $ClientFingerprint $ServerFingerprint $port
        if ($LASTEXITCODE -ne 0) { throw "Reject scenario failed: $name" }
      }
      foreach ($entry in @(@('--disconnect',$DisconnectPort),@('--cancel',$CancelPort))) {
        if ($entry[1] -eq 0) {continue}
        if ($entry[1] -lt 1 -or $entry[1] -gt 65535) {throw 'Invalid disconnect or cancel fixture port.'}
        & .\winhttp-test.exe $entry[0] $ClientFingerprint $ServerFingerprint $entry[1]
        if ($LASTEXITCODE -ne 0) {throw "Lifecycle fixture failed: $($entry[0])"}
      }
    }
  } finally { Pop-Location }
} finally { Remove-Item -LiteralPath $build -Recurse -Force }
