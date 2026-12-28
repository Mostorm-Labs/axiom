"""No paths or payloads accepted. Build two disposable inert x64 images."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys

import autosign
from ci01 import diagnostic


def fixtures(root):
    vs = Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
    tools = subprocess.check_output([vs, '-products', '*', '-prerelease', '-utf8', '-find',
                                     r'VC\Tools\MSVC\14.51.*\bin\Hostx64\x64\cl.exe'],
                                    stderr=subprocess.DEVNULL).decode('utf8').splitlines()
    compiler = Path(tools[0])
    if not compiler.is_absolute() or not re.search(r'/MSVC/14\.51\.\d+/bin/Hostx64/x64/cl\.exe$', compiler.as_posix(), re.I):
        raise ValueError('compiler')
    system = os.environ['SystemRoot']
    env = dict(SystemRoot=system, TEMP=str(root), TMP=str(root),
               PATH=str(compiler.parent)+';'+str(Path(system)/'System32'))
    paths = root/'axiom.dll', root/'axiom_example.exe'
    for path, source, flags in (
        (paths[0], '__declspec(dllexport) int sample(void){return 0;}', ['/dll','/noentry']),
        (paths[1], 'int entry(void){return 0;}', ['/entry:entry','/subsystem:console']),
    ):
        with path.with_suffix('.c').open('x', encoding='ascii') as f:
            f.write(source)
        subprocess.run([compiler, '/nologo', '/Zl', f.name, '/link', '/nodefaultlib',
                        '/incremental:no', '/out:'+path.name, *flags], check=True, cwd=root,
                       env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        autosign.regular(path)
    return paths


def main():
    phase = 'admission'
    try:
        e = os.environ
        if len(sys.argv) != 1 or not diagnostic(e) or not re.fullmatch('[a-fA-F0-9]{64}', e.get('WINDOWS_SIGNER_SHA256','')):
            raise ValueError()
        root = Path(e['RUNNER_TEMP'])/('sdk-'+e['GITHUB_RUN_ID'])
        if root.resolve() != root or any(root.iterdir()):
            raise ValueError()
        print('Disposable diagnostic fixtures only', flush=True)
        phase = 'fixture-build'
        paths = fixtures(root)
        expected = {p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in paths}
        phase = 'diagnostic-signing'
        autosign._batch(root, paths, expected, product=False)
        print('Disposable fixtures verified only')
        return 0
    except Exception:
        print('Diagnostic failed:', phase)
        return 1


if __name__ == '__main__':
    sys.exit(main())
