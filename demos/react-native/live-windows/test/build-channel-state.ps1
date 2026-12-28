$ErrorActionPreference = 'Stop'
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  throw 'Use an x64 Visual Studio developer environment with the Windows SDK.'
}
$test = Join-Path $PSScriptRoot 'channel-state.test.cpp'
$fenceTest = Join-Path $PSScriptRoot 'callback-fence.test.cpp'
$build = Join-Path ([IO.Path]::GetTempPath()) ('axiom-channel-test-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $build | Out-Null
try {
  Push-Location $build
  try {
    & cl.exe /nologo /std:c++17 /UNDEBUG /EHsc /W4 /WX $test /Fe:channel-state-test.exe
    if ($LASTEXITCODE -ne 0) { throw 'Channel state compilation failed.' }
    & .\channel-state-test.exe
    if ($LASTEXITCODE -ne 0) { throw 'Channel state test failed.' }
    & cl.exe /nologo /std:c++17 /UNDEBUG /EHsc /W4 /WX $fenceTest /Fe:callback-fence-test.exe
    if ($LASTEXITCODE -ne 0) { throw 'Callback fence compilation failed.' }
    & .\callback-fence-test.exe
    if ($LASTEXITCODE -ne 0) { throw 'Callback fence test failed.' }
  } finally { Pop-Location }
} finally { Remove-Item -LiteralPath $build -Recurse -Force }
