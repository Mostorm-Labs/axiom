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
$root = Join-Path $env:RUNNER_TEMP "sdk-$env:GITHUB_RUN_ID"
mkdir $root | Out-Null
curl.exe -q -fsSL --retry 4 --retry-all-errors https://api.nuget.org/v3-flatcontainer/python/3.12.10/python.3.12.10.nupkg -o "$root\py.zip"
if ((Get-FileHash "$root\py.zip").Hash -ne '0eb85c2dfccccf1b17352de4c397f69194035b7d37149eacc16f1147d93de3b8') { throw 'Python SHA256 mismatch' }
tar.exe -xf "$root\py.zip" -C "$root" tools
if ($LASTEXITCODE) { throw 'Python archive failed' }
& "$root\tools\python.exe" -I -m venv "$root\v"
if ($LASTEXITCODE) { throw 'venv failed' }
$python = "$root\v\Scripts\python.exe"
& $python -c "import sys; print(sys.version); assert sys.version_info[:2]==(3,12)"
if ($LASTEXITCODE) { throw 'Python 3.12 required' }
foreach ($attempt in 1..4) {
  & $python -m pip --isolated --disable-pip-version-check install --retries 5 --timeout 60 --no-cache-dir --only-binary=:all: --no-deps cmake==3.30.5 ninja==1.11.1.4
  if (!$LASTEXITCODE) { break }
  Start-Sleep -Seconds (5 * $attempt)
}
if ($LASTEXITCODE) { throw 'tool setup failed' }
"ROOT=$root" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_ENV
"$root\v\Scripts" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_PATH
"AXIOM_SDK_STORE=$root\store" | Out-File -Encoding utf8 -Append -FilePath $env:GITHUB_ENV
