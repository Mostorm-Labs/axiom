$ErrorActionPreference = 'Stop'
$vs = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
foreach ($tool in 'python','py','git','pwsh','cmake','ninja') {
  $cmd = Get-Command "$tool.exe" -ErrorAction SilentlyContinue
  if ($cmd) { Write-Output "$tool $($cmd.Version)" } else { Write-Output "$tool missing" }
}
$compilers = @(& $vs -products '*' -prerelease -find 'VC\Tools\MSVC\*\bin\Hostx64\x64\cl.exe')
$compilers | ForEach-Object { ($_ -split 'MSVC\\')[1].Split('\')[0] }
$cl = $compilers | Where-Object { $_ -match 'MSVC\\14\.51\.' } | Select-Object -First 1
if (!$cl) { throw 'Locked MSVC 14.51 x64 not installed' }
$vc = (Get-Item $cl).Directory.Parent.Parent.Parent.Parent.Parent.Parent.FullName
"VCVARS=$vc\Auxiliary\Build\vcvars64.bat" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_ENV
$ci01 = $env:RUNNER_NAME -ceq 'windows-ci-01' -and $env:GITHUB_JOB -cin 'rehearse','build-windows'
$base = if ($ci01 -and $env:GITHUB_JOB -ceq 'build-windows') { $env:AXIOM_WINDOWS_RUN_ROOT } else { $env:RUNNER_TEMP }
if (!$base -or ![IO.Path]::IsPathRooted($base)) { throw 'Invalid tools root' }
$root = Join-Path $base "sdk-$env:GITHUB_RUN_ID"
if ($ci01) {
  if (Test-Path -LiteralPath $root) { throw 'Stale Windows working directory' }
  $env:AXIOM_PRIVATE_DIRECTORY = $root
  try { & "$PSScriptRoot\windows-private.ps1"; if ($LASTEXITCODE -ne 0) { throw 'Private tools directory rejected' } } finally { Remove-Item Env:AXIOM_PRIVATE_DIRECTORY -ErrorAction SilentlyContinue }
} else {
  mkdir $root | Out-Null
}
if ($ci01) {
  $env:TEMP = $env:TMP = (New-Item -ItemType Directory "$root\tmp").FullName
  "TEMP=$env:TEMP","TMP=$env:TMP" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_ENV
}
$digest = '0eb85c2dfccccf1b17352de4c397f69194035b7d37149eacc16f1147d93de3b8'
$seed = Join-Path (Split-Path $env:RUNNER_TEMP) "axiom-python-$digest.zip"
if (!$ci01 -and (Test-Path -LiteralPath $seed -PathType Leaf) -and
    !((Get-Item -LiteralPath $seed).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
  Copy-Item -LiteralPath $seed -Destination "$root\py.zip"
}
if (!(Test-Path "$root\py.zip") -or (Get-FileHash "$root\py.zip").Hash -ne $digest) {
  curl.exe -q -fsSL --retry 4 --retry-all-errors https://api.nuget.org/v3-flatcontainer/python/3.12.10/python.3.12.10.nupkg -o "$root\py.zip"
  if ($LASTEXITCODE -or (Get-FileHash "$root\py.zip").Hash -ne $digest) { throw 'Python SHA256 mismatch' }
  if (!$ci01 -and (!(Test-Path -LiteralPath $seed) -or !((Get-Item -LiteralPath $seed).Attributes -band [IO.FileAttributes]::ReparsePoint))) {
    Copy-Item "$root\py.zip" -Destination "$root\verified.zip"
    Move-Item "$root\verified.zip" -Destination $seed -Force
  }
}
tar.exe -xf "$root\py.zip" -C "$root" tools
if ($LASTEXITCODE) { throw 'Python archive failed' }
& "$root\tools\python.exe" -I -m venv "$root\v"
if ($LASTEXITCODE) { throw 'venv failed' }
$python = "$root\v\Scripts\python.exe"
& $python -c "import sys; print(sys.version); assert sys.version_info[:2]==(3,12)"
if ($LASTEXITCODE) { throw 'Python 3.12 required' }
& $python -I "$PSScriptRoot\..\routing\locked-wheels.py"
if ($LASTEXITCODE) { throw 'tool setup failed' }
"ROOT=$root" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_ENV
"$root\v\Scripts" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_PATH
"AXIOM_SDK_STORE=$root\store" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_ENV
