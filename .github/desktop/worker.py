"""Ordinary desktop half, pinned to one local Windows build. Does not contact GitHub."""
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import traceback
import xml.etree.ElementTree as ET
import zipfile

ROOT = Path.cwd().resolve()
BIN = ROOT / 'cmake/bin'
ADAPTER = ROOT/'adapter/axiom_windows_public_adapter_tests.exe'
SDK = ROOT/'install'
HANDOFF = Path(os.environ['AX_PACKET']).parent
PIN = os.environ['AX_SHA']
REQUEST = json.loads((ROOT/'request.json').read_text(encoding='ascii'))
TEST = 'SDKWindowsPublicAdapter'


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def session():
    sid = ctypes.c_uint32()
    win = ctypes.windll
    if not win.kernel32.ProcessIdToSessionId(os.getpid(),ctypes.byref(sid)) or sid.value != 1 or win.shell32.IsUserAnAdmin():
        raise RuntimeError('Expected a non-elevated Session 1 desktop')
    if not REQUEST.get('visual'):
        return sid.value
    user = win.user32
    user.OpenInputDesktop.restype = ctypes.c_void_p
    desktop = user.OpenInputDesktop(0, False, 1)
    if not desktop:
        raise RuntimeError('No accessible input desktop')
    try:
        name = ctypes.create_unicode_buffer(128)
        needed = ctypes.c_ulong()
        if (win.kernel32.WTSGetActiveConsoleSessionId() != sid.value
                or not user.GetUserObjectInformationW(ctypes.c_void_p(desktop), 2, name, ctypes.sizeof(name), ctypes.byref(needed))
                or name.value.lower() != 'default'):
            raise RuntimeError('Expected an active unlocked console')
    finally:
        user.CloseDesktop(ctypes.c_void_p(desktop))
    return sid.value


def command(args, log, timeout=540):
    with log.open('w',encoding='utf-8') as f:
        code = subprocess.run([str(a) for a in args],stdout=f,stderr=subprocess.STDOUT,
                              timeout=timeout,stdin=subprocess.DEVNULL).returncode
    if code:
        print(log.read_text(encoding='utf-8',errors='replace')[-2400:])
        raise RuntimeError(f'{log.name} exit code {code}')


def run():
    sid = session()
    print('Ordinary interactive Session', sid, 'run',REQUEST['run'],flush=True)
    require(digest(ROOT.parent/'request.zip')==PIN.lower(),'Wrong input digest')
    require(digest(ADAPTER)==REQUEST['adapter'],'Adapter hash mismatch')
    require(digest(SDK/'bin/axiom.dll')==REQUEST['dll'],'SDK hash mismatch')
    require('14.51.' in (shutil.which('cl.exe') or ''),'Wrong MSVC toolset')
    os.environ.update(AXIOM_EXPECTED_REVISION=REQUEST['revision'],AXIOM_BUILD_NUMBER=REQUEST['build'].split('.')[-1],
                      AXIOM_VERIFICATION_OUTPUT_DIR=str(ROOT/'evidence'),PYTHONUTF8='1',
                      AXIOM_DEMO_PYTHON=sys.executable)
    sys.path.insert(0,str(ROOT))
    from gate import check_demo, check_tests, verify_receipt
    from verification.sdk_windows_dll.run_external import verify_exports
    (ROOT/'evidence').mkdir()
    result = dict(**REQUEST,session=sid,status='FAIL')
    step = 'desktop-test'
    try:
        print('1/3  CTest SDKWindowsPublicAdapter',flush=True)
        # Relocate the single generated test entry, keeping return 77 a skip and failing on any skip.
        testfile=ADAPTER.parent/'CTestTestfile.cmake'
        testfile.write_text(testfile.read_text().replace('${CMAKE_CURRENT_LIST_DIR}',ADAPTER.parent.as_posix()),encoding='utf-8')
        command([BIN/'ctest.exe','--test-dir',ADAPTER.parent,'-R','^'+TEST+'$','--no-tests=error',
                 '--output-on-failure','--output-junit',ROOT/'ui.xml'], ROOT/'adapter.log',180)
        check_tests(ET.parse(ROOT/'ui.xml').getroot(),{TEST})
        result['gui']=TEST
        print('PASS  SDKWindowsPublicAdapter',flush=True)
        consumer=ROOT/'verification/sdk_windows_dll/run_external.py'
        def verify(prefix, label, deploy=False):
            report=ROOT/(label+'.json')
            args=[sys.executable,'-I','-X','utf8',consumer,'--prefix',prefix,'--font-assets',ROOT/'assets','--output',report]
            if deploy:
                args+=['--export-dir',ROOT/'demo']
            command(args,ROOT/(label+'.log'))
            r=json.loads(report.read_text(encoding='utf-8'))
            b=r['build_identity']
            require(r['status']=='PASS' and r['dll_sha256']==REQUEST['dll'] and b['sdkVersion']==REQUEST['build']
                    and b['sourceRevision']==REQUEST['revision'] and not b['dirty'],
                    'Consumer identity mismatch')
            verify_exports(r['exports'])
            result[label]=r['dll_sha256']
            print('PASS ',label,'DLL SHA256',r['dll_sha256'],'exports',len(r['exports']),flush=True)
        step = 'installed'
        print('2/3  Install consumer, C loader, bridge, exports and deployed demo',flush=True)
        verify(SDK,'installed',True)
        step = 'package'
        sdkzip = ROOT/'packages/axiom-sdk-windows.zip'
        with zipfile.ZipFile(ROOT/'packages/axiom-demo-windows.zip') as z:
            z.extractall(ROOT/'unpacked-demo')
        app = ROOT/'unpacked-demo/axiom_example.exe'
        require(digest(app.parent/'axiom.dll')==REQUEST['dll'],'Packaged demo DLL mismatch')
        # The demo's self-test looks for its three fixtures next to the executable.
        for ext in ('png','jpg','webp'):
            shutil.copy2(app.parent/'example/fixtures'/('sample.'+ext),app.parent)
        session()
        command([app,'--test'],ROOT/'demo.log',120)
        session()
        if REQUEST.get('visual'):
            from visual import exercise
            check_demo((ROOT/'demo.log').read_text(encoding='utf-8').splitlines(), REQUEST)
            exercise(app, session)
        command(['dumpbin','/dependents',app],ROOT/'imports.log',120)
        imports = (ROOT/'imports.log').read_text(errors='replace').lower()
        require(not any(x in imports for x in ('vcruntime','msvcp','ucrtbase')), 'Demo CRT mismatch')
        print('3/3  ZIP consumer, C loader, bridge and exports',flush=True)
        with zipfile.ZipFile(sdkzip) as z:
            require(z.testzip() is None,'Archive CRC failure')
            z.extractall(ROOT/'unpacked-sdk')
        step = 'unpacked'
        verify(ROOT/'unpacked-sdk','unpacked')
        for name in ('installed.json','unpacked.json','ui.xml'):
            with (HANDOFF/name).open('r+b') as target:
                target.write((ROOT/name).read_bytes())
        result.update(status='PASS')
        verify_receipt(REQUEST,result)
    except Exception:
        result.update(status='FAIL',failedStep=step)
        traceback.print_exc()
    result.update(packet=PIN)
    data = json.dumps(result,indent=2)
    print(data,flush=True)
    with (HANDOFF/'response.json').open('r+b') as f:
        require(f.read(1)==b'', 'This one-shot request is already completed')
        f.write(data.encode('ascii'))
    print('Receipt returned to CI.',flush=True)
    return 0 if result['status']=='PASS' else 1


if __name__ == '__main__':
    # Import the small receipt validator from this reviewed launcher only.
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    sys.exit(run())
