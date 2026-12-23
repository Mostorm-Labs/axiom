"""Probe registered VS installations before modifying a hosted image."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def environment(root):
    vc = root / 'VC'
    activate = vc / 'Auxiliary/Build/vcvars64.bat'
    if not activate.is_file() or not any((vc / 'Tools/MSVC').glob('14.51.*/bin/Hostx64/x64/cl.exe')):
        return None
    # Use the registered installation's environment, not a cached compiler tree.
    command = f'call "{activate}" -vcvars_ver=14.51 >nul && set'
    result = subprocess.run([Path(os.environ['SystemRoot']) / 'System32/cmd.exe', '/d', '/u', '/c', command], capture_output=True)
    if result.returncode:
        return None
    env = {}
    for line in result.stdout.decode('utf-16-le').splitlines():
        key, sep, value = line.partition('=')
        if sep and key.upper() in ('PATH', 'INCLUDE', 'LIB', 'LIBPATH', 'VCTOOLSVERSION',
                                   'VCTOOLSINSTALLDIR', 'WINDOWSSDKDIR', 'WINDOWSSDKVERSION',
                                   'VCINSTALLDIR', 'VSINSTALLDIR', 'UNIVERSALCRTSDKDIR', 'UCRTVERSION'):
            env[key.upper()] = value
    return env if usable(vc, env) else None


def usable(vc, env):
    version = env.get('VCTOOLSVERSION', '')
    if not version.startswith('14.51.') or not version[6:].isdigit():
        return False
    tools = vc / 'Tools/MSVC' / version / 'bin/Hostx64/x64'
    for binary in ('cl.exe', 'link.exe'):
        found = shutil.which(binary, path=env.get('PATH', ''))
        if not found or Path(found).resolve() != (tools / binary).resolve():
            return False
    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / 'probe.cpp'
        source.write_text('#include <windows.h>\n#include <vector>\n'
                          'static_assert(sizeof(void*) == 8);\n#ifndef _M_X64\n#error x64 required\n#endif\nint main() {}\n')
        return subprocess.run([tools / 'cl.exe', '/nologo', source.name], cwd=directory,
                              env={**os.environ, **env}, capture_output=True).returncode == 0


def main():
    finder = Path(os.environ['ProgramFiles(x86)']) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    roots = subprocess.check_output([finder, '-products', '*', '-prerelease', '-utf8',
                                     '-property', 'installationPath']).decode('utf-8-sig').splitlines()
    for root in roots:
        if not Path(root).is_absolute():
            continue
        env = environment(Path(root))
        if env:
            with open(os.environ['GITHUB_ENV'], 'a', encoding='utf-8') as output:
                for name, value in env.items():
                    print(f'{name}={value}', file=output)
            with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
                print('ready=true', file=output)
            print('Reusing registered MSVC 14.51 x64 after compile/link probe')
            return
    print('No usable registered 14.51 toolset, using Visual Studio Installer')


if __name__ == '__main__':
    main()
