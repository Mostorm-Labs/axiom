"""No paths or payloads accepted. Build two disposable inert x64 images."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import shutil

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


def process(base, kind, action, digest):
    root = base/kind
    stage = root/'autosign'
    name = 'axiom.dll' if kind == 'DLL' else 'axiom_example.exe'
    if base.resolve() != base or root.resolve() != root or root.is_junction():
        raise ValueError()
    if action == 'prepare':
        if any(base.iterdir()):
            raise ValueError()
        root.mkdir()
        path = fixture(root, kind)
        data = path.read_bytes()
        autosign.check_image(data, None, kind == 'DLL')
        stage.mkdir()
        with (stage/name).open('xb') as out:
            out.write(data)
        return hashlib.sha256(data).hexdigest()
    if action == 'cleanup':
        if root.exists():
            shutil.rmtree(root)
        if any(base.iterdir()):
            raise ValueError()
        return 'absent'
    if action != 'check':
        raise ValueError()
    queue = stage/'private/all_files'
    if queue.resolve() != queue or set(queue.iterdir()) != {queue/name}:
        raise ValueError()
    for path in (root/name, stage/name, queue/name):
        autosign.regular(path)
    original = (stage/name).read_bytes()
    if hashlib.sha256(original).hexdigest() != digest or (root/name).read_bytes() != original:
        raise ValueError()
    signed = (queue/name).read_bytes()
    if signed == original:
        return 'unchanged'
    autosign.check_image(original, signed, kind == 'DLL')
    return hashlib.sha256(signed).hexdigest()


def main():
    print('Fixture python-entry', flush=True)
    e = os.environ
    kind = e.get('AXIOM_FIXTURE')
    if (kind not in ('EXE','DLL') or len(sys.argv) != 1 or not diagnostic(e)
            or not re.fullmatch('[a-fA-F0-9]{64}', e.get('AXIOM_RUN_SIGNER_DIGEST',''))):
        print('Fixture admission failed')
        return 1
    try:
        print(process(Path(e['RUNNER_TEMP'])/('sdk-'+e['GITHUB_RUN_ID']), kind,
                      e['AXIOM_FIXTURE_ACTION'], e.get('AXIOM_FIXTURE_DIGEST')))
        return 0
    except Exception:
        return 1


if __name__ == '__main__':
    sys.exit(main())
