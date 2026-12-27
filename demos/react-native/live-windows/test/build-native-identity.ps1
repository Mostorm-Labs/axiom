$ErrorActionPreference = 'Stop'
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  throw 'Use an x64 Visual Studio developer environment with the Windows SDK.'
}
$source = Join-Path $PSScriptRoot '..\..\hosts\windows\AxiomDemoLiveIdentity.cpp'
$test = Join-Path $PSScriptRoot 'native-identity.test.cpp'
$build = Join-Path ([IO.Path]::GetTempPath()) ('axiom-live-identity-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $build | Out-Null
try {
  Push-Location $build
  try {
    & cl.exe /nologo /std:c++17 /UNDEBUG /EHsc /W4 /WX $source $test /Fe:identity-test.exe /link crypt32.lib ncrypt.lib winhttp.lib advapi32.lib
    if ($LASTEXITCODE -ne 0) { throw 'Native identity compilation failed.' }
    & .\identity-test.exe
    if ($LASTEXITCODE -ne 0) { throw 'Native identity test failed.' }
  } finally { Pop-Location }
} finally { Remove-Item -LiteralPath $build -Recurse -Force }
