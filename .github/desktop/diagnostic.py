"""No paths or payloads accepted. Build two disposable inert x64 images."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import shutil
import time

import autosign
from ci01 import diagnostic


def fixture(root, kind):
    vs = Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
    tools = subprocess.check_output([vs, '-products', '*', '-prerelease', '-utf8', '-find',
                                     r'VC\Tools\MSVC\14.51.*\bin\Hostx64\x64\cl.exe'],
                                    stderr=subprocess.DEVNULL).decode('utf-8-sig').splitlines()
    compiler = Path(tools[0])
    if not compiler.is_absolute() or not re.search(r'/MSVC/14\.51\.\d+/bin/Hostx64/x64/cl\.exe$', compiler.as_posix(), re.I):
        raise ValueError('compiler')
    system = os.environ['SystemRoot']
    env = dict(SystemRoot=system, TEMP=str(root), TMP=str(root),
               PATH=str(compiler.parent)+';'+str(Path(system)/'System32'))
    if kind == 'EXE':
        path = root/'axiom_example.exe'
        source = 'int entry(void){return 0;}'
        flags = ['/entry:entry','/subsystem:console']
    elif kind == 'DLL':
        path = root/'axiom.dll'
        source = '__declspec(dllexport) int sample(void){return 0;}'
        flags = ['/dll','/noentry']
    else:
        raise ValueError('kind')
    with path.with_suffix('.c').open('x', encoding='ascii') as f:
        f.write(source)
    subprocess.run([compiler, '/nologo', '/Zl', f.name, '/link', '/nodefaultlib',
                    '/incremental:no', '/out:'+path.name, *flags], check=True, cwd=root,
                   env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    autosign.regular(path)
    return path


def main():
    start = time.monotonic()
    print('Fixture python-entry', flush=True)
    phase = 'admission'
    e = os.environ
    kind = e.get('AXIOM_FIXTURE')
    if (kind not in ('EXE','DLL') or len(sys.argv) != 1 or not diagnostic(e)
            or not re.fullmatch('[a-fA-F0-9]{64}', e.get('WINDOWS_SIGNER_SHA256',''))):
        print('Fixture admission failed')
        return 1
    phase = 'private-directory'
    owned = False
    result = 1
    try:
        base = Path(e['RUNNER_TEMP'])/('sdk-'+e['GITHUB_RUN_ID'])
        if base.resolve() != base or any(base.iterdir()):
            raise ValueError()
        root = base/kind
        root.mkdir()
        owned = True
        phase = 'compile'
        print('Fixture compile start', flush=True)
        path = fixture(root, kind)
        print('Fixture compile ok', flush=True)
        phase = 'sign-verify'
        expected = {path.name:hashlib.sha256(path.read_bytes()).hexdigest()}
        autosign._batch(root, (path,), expected, product=False)
        result = 0
    except autosign.ItemFailure:
        print('Fixture single-output failed', flush=True)
        result = 12
    except Exception:
        print('Fixture', phase, 'failed', flush=True)
    finally:
        if owned:
            try:
                shutil.rmtree(root)
                if any(base.iterdir()):
                    raise ValueError()
                print('Fixture cleanup absent', flush=True)
            except Exception:
                print('Fixture cleanup failed', flush=True)
                result = 1
    print('Fixture elapsed-ms', int((time.monotonic()-start)*1000), flush=True)
    return result


if __name__ == '__main__':
    sys.exit(main())
