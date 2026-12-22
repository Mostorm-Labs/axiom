# NearHub Windows consumer checks

`nearhub.cpp` is the public C/C++ DLL consumer registered as
`ExternalAxiomNearHub`. It requires an interactive desktop with a working D3D12
composition surface. It imports a synthetic page using the C++ facade, saves and
reopens it, then tests the C ABI with a 1,000-row >256 KiB envelope, progress,
cancellation, retry and stale handles. Run the normal
`verification/sdk_windows_dll/run_external.py` consumer workflow with the
matching installed SDK; see `sdk/windows/README.md`. A build or a session-0
failure to create a swap chain is not a successful renderer/import test.

`native_headless.c` is a narrower synthetic Native C ABI smoke test. In an MSVC
Developer Command Prompt with the installed Native SDK paths supplied:

```bat
cl /nologo /W4 /WX /wd4191 /I"%AXIOM_NATIVE_SDK%\include" native_headless.c /Fe:native_headless.exe
native_headless.exe "%AXIOM_NATIVE_SDK%\bin\axiom.dll"
```

It dynamically verifies the import and binary output exports, creates a session,
copies/releases a binary-call JSON result and checks that import is rejected
without an attached view. It never renders, performs a successful import, or
proves behavior on an interactive desktop. Use a disposable install and no
product database for either test.
