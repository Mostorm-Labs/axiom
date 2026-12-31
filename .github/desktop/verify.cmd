@echo off
setlocal
if "%GITHUB_JOB%"=="build-windows" (
  cd /d "%AXIOM_WINDOWS_RUN_ROOT%\w%GITHUB_RUN_ID%" || exit /b 1
) else (
  cd /d "%GITHUB_WORKSPACE%\w%GITHUB_RUN_ID%" || exit /b 1
)
call "%VCVARS%" -vcvars_ver=14.51 || exit /b 1
set "PATH=%ROOT%\v\Scripts;%PATH%"
python -B tools\fc08\check_runtime_inputs.py || exit /b 1
python -B -m unittest discover .github\desktop || exit /b 1
python -c "import shutil; p=shutil.which('cl.exe'); print(p); assert '14.51.' in p and 'hostx64' in p.lower()" || exit /b 1
cmake --version
ninja --version
python .github\routing\core.py || exit /b 1
python tools/setup_build_environment.py --core --semantic --target windows-x64-msvc-static --facts-output out/facts.json --status || exit /b 1
python tools/setup_build_environment.py --semantic --target windows-x64-msvc-static --offline --status || exit /b 1
python tools/skia/fetch.py --profile tools/skia/profiles/r1-full-v1.json --lock r1-full-skia-sdk.lock.json --target windows-x64-d3d12 --variant release || exit /b 1
python .github\desktop\submit.py --platform windows --facts out/facts.json --skia .deps/skia-sdk/windows-x64-d3d12/release --build out/b --output "%ROOT%\packet\packages" --revision %GITHUB_SHA% || exit /b 1
