@echo off
setlocal
call "%VCVARS%" -vcvars_ver=14.51 || exit /b 1
set "PATH=%ROOT%\v\Scripts;%CD%\.deps\node;%PATH%"
if "%~1"=="joint" (
  if not exist out\install\native-manifest.json exit /b 1
) else (
  python tools/bootstrap_deps.py --node || exit /b 1
  python .github\routing\core.py || exit /b 1
  python tools/release/build_native_sdk.py --target windows-x64 --build out/b --output out/install || exit /b 1
)
python tools/release/native_package.py --platform windows --install windows-x64=out/install --output out/rn-windows --revision %GITHUB_SHA% || exit /b 1
mkdir out\rn-tarballs || exit /b 1
set "NPM_CONFIG_CACHE=%ROOT%\npm"
set "NPM_CONFIG_USERCONFIG=%ROOT%\empty.npmrc"
type nul > "%NPM_CONFIG_USERCONFIG%"
call "%CD%\.deps\node\npm.cmd" pack ./out/rn-windows --ignore-scripts --pack-destination out/rn-tarballs || exit /b 1
