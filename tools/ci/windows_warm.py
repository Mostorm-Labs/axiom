"""PR-only preparation for the shared Windows SDK and RNW Ninja graph."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import tempfile

from tools.release.reuse_msvc import usable

SDK = '10.0.26100.0'
VARIABLES = frozenset(('PATH INCLUDE LIB LIBPATH VCTOOLSVERSION VCTOOLSINSTALLDIR VCINSTALLDIR VSINSTALLDIR '
                       'WINDOWSSDKDIR WINDOWSSDKVERSION WINDOWSSDKLIBVERSION UNIVERSALCRTSDKDIR UCRTVERSION '
                       'VSCMD_ARG_HOST_ARCH VSCMD_ARG_TGT_ARCH VISUALSTUDIOVERSION VSCMD_VER '
                       'WINDOWSSDKBINPATH WINDOWSSDKVERBINPATH EXTENSIONSDKDIR').split())


def run(*args):
    start = time.monotonic()
    subprocess.run(args, check=True)
    print(f"{args[0]} {args[1]} finished after {time.monotonic()-start:.1f}s", flush=True)


def registered(env):
    # Resolve one coherent installation. A PATH hit alone may be a different
    # compiler, SDK, target architecture or a broken side-by-side installation.
    if (env.get('WINDOWSSDKVERSION', '').rstrip('\\/') != SDK or env.get('UCRTVERSION', '').rstrip('\\/') != SDK
            or any(env.get(k, '').lower() != 'x64' for k in ('VSCMD_ARG_HOST_ARCH', 'VSCMD_ARG_TGT_ARCH'))
            or not all(env.get(k) for k in ('WINDOWSSDKDIR', 'VCINSTALLDIR', 'LIB', 'INCLUDE', 'PATH'))):
        return False
    kit = Path(env['WINDOWSSDKDIR'])
    for var, folder, file in [('INCLUDE', 'Include', 'um/Windows.h'), ('INCLUDE', 'Include', 'ucrt/stdio.h'),
                              ('LIB', 'Lib', 'um/x64/kernel32.lib'), ('LIB', 'Lib', 'ucrt/x64/ucrt.lib')]:
        item = kit / folder / SDK / file
        if not item.is_file() or item.parent not in map(Path, env[var].split(';')):
            return False
    return bool(shutil.which('MSBuild.exe', path=env['PATH'])) and usable(Path(env['VCINSTALLDIR']), env)


def activate(root):
    script = root / 'VC/Auxiliary/Build/vcvars64.bat'
    if not script.is_file() or not any((root/'VC/Tools/MSVC').glob('14.51.*/bin/Hostx64/x64/cl.exe')):
        return None
    # Let cmd expand the registered path inside the batch file. Quoting a
    # command string through list2cmdline breaks paths under Program Files.
    with tempfile.TemporaryDirectory() as directory:
        batch = Path(directory) / 'activate.cmd'
        batch.write_text(f'@echo off\ncall "%AXIOM_VCVARS%" {SDK} -vcvars_ver=14.51 >nul || exit /b 1\nset\n',
                         encoding='ascii')
        result = subprocess.run([Path(os.environ['SystemRoot'])/'System32/cmd.exe', '/d', '/u', '/c', batch.name],
                                cwd=directory, env={**os.environ, 'AXIOM_VCVARS': str(script)}, capture_output=True)
    if result.returncode:
        return None
    env = {}
    for line in result.stdout.decode('utf-16-le').splitlines():
        key, _, value = line.partition('=')
        if key.upper() in VARIABLES:
            env[key.upper()] = value
    return env if registered(env) else None


def resolve():
    installer = Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer'
    roots = subprocess.check_output([installer/'vswhere.exe', '-products', '*', '-prerelease', '-utf8',
                                     '-property', 'installationPath']).decode('utf-8-sig').splitlines()
    roots = [Path(r) for r in roots if Path(r).is_absolute()]
    for root in roots:
        env = activate(root)
        if env:
            print('Reusing registered MSVC 14.51 x64 and SDK ' + SDK)
            return env
    if not roots:
        raise RuntimeError('Missing registered Visual Studio')
    # Use the same latest registered host as the existing installer on a miss.
    latest = subprocess.check_output([installer/'vswhere.exe', '-latest', '-products', '*', '-prerelease',
                                      '-utf8', '-property', 'installationPath']).decode('utf-8-sig').strip()
    if Path(latest) not in roots:
        raise RuntimeError('Visual Studio inventory changed during probing')
    print('Acquiring locked compiler and Windows SDK', flush=True)
    run('pwsh', '-NoProfile', '-File', 'tools/ci/windows_install.ps1', latest)
    env = activate(Path(latest))
    if not env:
        raise RuntimeError('Locked VS toolset or SDK unusable after installation')
    return env


def prepare(execute=run, toolchain=resolve):
    # Resolve the locked inputs in separate destinations while VS is installing.
    with ThreadPoolExecutor(max_workers=3) as workers:
        compiler = workers.submit(toolchain)
        skia = workers.submit(execute, sys.executable, 'tools/skia/fetch.py', '--profile',
                              'tools/skia/profiles/r1-full-v1.json', '--lock', 'r1-full-skia-sdk.lock.json',
                              '--target', 'windows-x64-d3d12', '--variant', 'release')
        execute(sys.executable, '-m', 'pip', 'install', 'cmake==3.30.5', 'ninja==1.11.1.4')
        execute(sys.executable, 'tools/setup_build_environment.py', '--core', '--semantic',
                '--target', 'windows-x64-msvc-static', '--facts-output', 'out/ci-facts.json', '--status')
        skia.result()
        return compiler.result()


def verify():
    env = {k.upper(): v for k, v in os.environ.items()}
    if not registered(env):
        raise RuntimeError('Activated x64 compiler, SDK or linker failed the registered MSVC probe')
    source = Path(os.environ['RUNNER_TEMP']) / 'verify-msvc.cpp'
    source.write_text('static_assert(_MSC_VER == 1951, "expected MSVC 14.51");\n')
    run('cl.exe', '/nologo', '/Zs', '/TP', str(source))
    run(sys.executable, 'tools/setup_build_environment.py', '--semantic', '--target',
        'windows-x64-msvc-static', '--offline', '--status')
    run(sys.executable, 'tools/skia/fetch.py', '--profile', 'tools/skia/profiles/r1-full-v1.json',
        '--lock', 'r1-full-skia-sdk.lock.json', '--target', 'windows-x64-d3d12',
        '--variant', 'release', '--offline')


def graph(build):
    commands = subprocess.check_output(['ninja', '-C', build, '-t', 'commands', 'canvas_runtime_render'],
                                       text=True, errors='replace')
    consumers = [line for line in commands.splitlines() if 'canvas_runtime_render.dir' in line
                 and re.search(r'[-/]Yu', line)]
    if (len(consumers) < 2 or not any(p.stat().st_size for p in build.rglob('*.pch'))
            or any(not re.search(r'[-/]MT\b', line) for line in consumers)):
        raise RuntimeError('Missing MSVC Release render precompiled-header consumers')
    print(f'Render: {len(consumers)} /MT compile edges reuse a target-local PCH')
    run('ninja', '-C', build, 'canvas_runtime_render')


def consumer(tasks, windows):
    if "windows-link" in tasks:
        if not windows or {"rnw-link", "native-link"} & set(tasks):
            raise ValueError("inconsistent Windows native selection")
        return "windows-link", "windows+native-link"
    if 'native-link' in tasks and not windows:
        raise ValueError('Missing shared Windows SDK build')
    if 'native-link' in tasks and 'rnw-link' not in tasks:
        return 'native-link', 'windows+native-link'
    return 'host', 'windows+rnw' if windows else 'rnw'


if __name__ == '__main__':
    if sys.argv[1] == 'verify':
        verify()
    elif sys.argv[1] == 'prepare':
        env = prepare()
        with open(os.environ['GITHUB_ENV'], 'a', encoding='utf-8') as output:
            for name, value in env.items():
                print(f'{name}={value}', file=output)
    elif sys.argv[1] == 'graph':
        graph(Path(sys.argv[2]))
    elif sys.argv[1] == 'scope':
        windows = os.environ['WINDOWS'].lower() == 'true'
        graph(Path('out/ci-build-windows' if windows else 'out/p1-native-build'))
        mode, receipt = consumer(json.loads(os.environ['PR_TARGETS']), windows)
        with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
            print('consumer=' + mode, file=output)
            print('receipt=' + receipt, file=output)
    else:
        raise SystemExit('expected prepare, verify, scope or graph')
