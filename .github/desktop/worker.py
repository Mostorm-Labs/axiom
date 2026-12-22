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
HANDOFF = Path(os.environ['ProgramData']) / 'AxiomUI-__PACKET_ID__'
PIN = '__PACKET_SHA__'
REQUEST = dict(run='__RUN__',attempt='1',workflow='__WORKFLOW__',
               revision='b50709eb54eb6049ec5739fe364f78d89b2953c8',
               dll='__DLL__',adapter='__ADAPTER__')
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
    require(json.loads((ROOT/'request.json').read_text())==REQUEST,'Wrong build request')
    require(digest(ROOT.parent/'request.zip')==PIN.lower(),'Wrong input digest')
    require(digest(ADAPTER)==REQUEST['adapter'],'Adapter hash mismatch')
    require(digest(SDK/'bin/axiom.dll')==REQUEST['dll'],'SDK hash mismatch')
    require('14.51.' in (shutil.which('cl.exe') or ''),'Wrong MSVC toolset')
    os.environ.update(AXIOM_EXPECTED_REVISION=REQUEST['revision'],AXIOM_BUILD_NUMBER='0',
                      AXIOM_VERIFICATION_OUTPUT_DIR=str(ROOT/'evidence'),PYTHONUTF8='1',
                      AXIOM_DEMO_PYTHON=sys.executable)
    sys.path.insert(0,str(ROOT))
    from tools.release.consumer_package import package
    from gate import check_tests,verify_receipt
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
            require(r['status']=='PASS' and r['dll_sha256']==REQUEST['dll'] and b['sdkVersion']=='2.3.0.0'
                    and b['sourceRevision']==REQUEST['revision'] and not b['dirty'] and len(r['exports'])==18,
                    'Consumer identity or exports mismatch')
            result[label]=r['dll_sha256']
            print('PASS ',label,'DLL SHA256',r['dll_sha256'],'exports',len(r['exports']),flush=True)
        step = 'installed'
        print('2/3  Install consumer, C loader, bridge, exports and deployed demo',flush=True)
        verify(SDK,'installed',True)
        step = 'package'
        sdkzip,demo = package('windows',SDK,ROOT/'demo',ROOT,ROOT/'packages',REQUEST['revision'])
        print('3/3  ZIP consumer, C loader, bridge and exports',flush=True)
        with zipfile.ZipFile(sdkzip) as z:
            require(z.testzip() is None,'Archive CRC failure')
            z.extractall(ROOT/'unpacked-sdk')
        step = 'unpacked'
        verify(ROOT/'unpacked-sdk','unpacked')
        result.update(status='PASS',build='2.3.0.0')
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
