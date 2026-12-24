"""Overlap the registered VS installer with independent, locked PR inputs."""
import os
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import time


def run(*args):
    start = time.monotonic()
    subprocess.run(args, check=True)
    print(f"{args[0]} {args[1]} finished after {time.monotonic()-start:.1f}s", flush=True)


def prepare(ready, execute=run):
    with ThreadPoolExecutor(max_workers=2) as workers:
        installer = None if ready else workers.submit(
            execute, 'pwsh', '-NoProfile', '-File', 'tools/release/install_msvc_14_51.ps1')
        execute(sys.executable, '-m', 'pip', 'install', 'cmake==3.30.5', 'ninja==1.11.1.4')
        execute(sys.executable, 'tools/skia/fetch.py', '--profile', 'tools/skia/profiles/r1-full-v1.json',
                '--lock', 'r1-full-skia-sdk.lock.json', '--target', 'windows-x64-d3d12', '--variant', 'release')
        if installer:
            installer.result()


def verify():
    from tools.release.reuse_msvc import usable
    env = {k.upper(): v for k, v in os.environ.items()}
    if not usable(Path(env['VCINSTALLDIR']), env):
        raise RuntimeError('Activated x64 compiler or linker failed the registered MSVC probe')
    # Confirm the active compiler itself, independently of directory/version strings.
    subprocess.run(['cl.exe', '/nologo', '/Zs', '/TP', str(Path(os.environ['RUNNER_TEMP']) / 'verify-msvc.cpp')],
                   check=True)


if __name__ == '__main__':
    if sys.argv[1] == 'verify':
        (Path(os.environ['RUNNER_TEMP']) / 'verify-msvc.cpp').write_text(
            'static_assert(_MSC_VER == 1951, "expected MSVC 14.51");\n')
        verify()
    else:
        prepare(sys.argv[1] == 'ready')
