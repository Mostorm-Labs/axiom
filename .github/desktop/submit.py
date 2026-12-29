"""One-shot native Windows verification. Split the fixed gate at the interactive test."""
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
import zipfile

from gate import check_tests

repo = Path.cwd()
sys.path.insert(0, str(repo))
from tools.release import build_preview as preview
from tools.release.preview_package import sha256, stage_external_fonts

from tools.release.version_identity import read_identity
from tools.release.consumer_package import package
from tools.release.demo_package import stage_windows_example

root = Path(os.environ['ROOT'])
stage = root / 'packet'
gui = 'SDKWindowsPublicAdapter'
run = preview.run


def prepare(tests, build, output, revision, env):
    if revision != os.environ['GITHUB_SHA'] or gui not in tests or len(tests) != 34:
        raise ValueError('Unexpected source or native suite')
    only = json.loads(subprocess.check_output(['ctest','--test-dir',str(build),'-R','^'+gui+'$','--show-only=json-v1'],env=env))
    entry, = only['tests']
    test = Path(entry['command'][0])
    if (entry['name'] != gui or len(entry['command']) != 1 or test.name != 'axiom_windows_public_adapter_tests.exe'
            or not test.resolve().is_relative_to(build)):
        raise ValueError('Unexpected desktop test')
    junit = build / 'sdk-consumer-regressions.xml'
    run(['ctest','--test-dir',build,'-R','^('+'|'.join(sorted(tests-{gui}))+')$',
         '--no-tests=error','--output-on-failure','--output-junit',junit],env)
    check_tests(ET.parse(junit).getroot(),tests-{gui})
    print('::notice::Service CTest 33/33, desktop case pending')
    run([build/'runtime/semantic/tests/axiom_fc08_section_codec_tests.exe'],env)
    print('::notice::FC08 codec passed')
    prefix = stage / 'install'
    run(['cmake','--install',build,'--component','AxiomSDK','--prefix',prefix],env)
    signed = False
    if os.getenv('AXIOM_RECIPIENT'):
        from tools.release.local_delivery import sign_windows
        signed = sign_windows('windows', prefix/'bin/axiom.dll')
    stage_external_fonts(repo,stage/'assets')
    ad = stage / 'adapter'
    ad.mkdir()
    shutil.copy2(test, ad/test.name)
    for item in test.parent.glob('axiom-font.*'):
        shutil.copy2(item, ad/item.name)
    shutil.copytree(test.parent/'fonts',ad/'fonts')
    for dll in test.parent.glob('*.dll'):
        shutil.copy2(dll,ad/dll.name)
    # Only the selected registered test travels to the user session.
    (ad/'CTestTestfile.cmake').write_text(
        'add_test(SDKWindowsPublicAdapter "${CMAKE_CURRENT_LIST_DIR}/axiom_windows_public_adapter_tests.exe")\n'
        'set_tests_properties(SDKWindowsPublicAdapter PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)\n')
    # Only the service produces distributable bytes. The desktop cannot replace either archive.
    example, deploy, demo = build/'example', build/'deploy', build/'demo'
    stage_windows_example(repo, example)
    run(['cmake','-S',example,'-B',deploy,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',
         '-DAxiomSDK_DIR='+str(prefix/'lib/cmake/AxiomSDK'),'-DAXIOM_EXAMPLE_CRT=MT'],env)
    run(['cmake','--build',deploy,'--target','axiom_example'],env)
    demo.mkdir()
    for name in ('axiom_example.exe','axiom.dll','icudtl.dat'):
        shutil.copy2(deploy/name,demo/name)
    shutil.copytree(deploy/'share',demo/'share')
    shutil.copytree(stage/'assets',demo/'share/axiom',dirs_exist_ok=True)
    if signed:
        # Use the identical signed DLL for both consumer runs and the Demo.
        shutil.copy2(prefix/'bin/axiom.dll', demo/'axiom.dll')
        sign_windows('windows', demo/'axiom_example.exe')
    package('windows',prefix,demo,repo,stage/'packages',revision)
    if output.resolve() != (stage/'packages').resolve():
        raise ValueError('Unexpected distribution path')


from ci01 import qualified
if qualified(os.environ):
    # CI-01 must first exercise the unsigned installation. The public age
    # recipient is supplied to local_delivery only after both desktop rounds.
    if os.getenv('AXIOM_RECIPIENT'):
        raise RuntimeError('Premature desktop delivery')
elif os.getenv('PORTABLE') == 'true':
    if (os.environ['RUNNER_ENVIRONMENT'] != 'github-hosted' or os.environ['GITHUB_REPOSITORY_ID'] != '1306396623'
            or (os.environ['RUNNER_OS'], os.environ['RUNNER_ARCH']) != ('Windows', 'X64')
            or os.environ['GITHUB_EVENT_NAME'] not in ('push', 'workflow_dispatch')
            or not re.fullmatch(r'refs/(heads/main|tags/v[0-9]+\.[0-9]+\.[0-9]+)', os.environ['GITHUB_REF'])
            or os.environ['GITHUB_WORKFLOW_REF'] != 'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@' + os.environ['GITHUB_REF']
            or os.environ['PARENT_RUN'] != os.environ['GITHUB_RUN_ID'] or os.environ['DELIVER'] != 'true'
            or os.environ['AXIOM_BUILD_NUMBER'] != os.environ['GITHUB_RUN_NUMBER']):
        raise RuntimeError('Unexpected hosted producer')
elif os.environ['RUNNER_NAME'] != 'windows-ci-02' or os.environ['RUNNER_ENVIRONMENT'] != 'self-hosted':
    raise RuntimeError('Unexpected desktop producer')
if os.environ['GITHUB_RUN_ATTEMPT'] != '1':
    raise RuntimeError('Unexpected runner or attempt')
preview.main(desktop_gate=prepare)
revision = os.environ['GITHUB_SHA']
identity = read_identity(repo)

def copy(rel):
    dest = stage / rel
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copy2(repo/rel,dest)

for name in ('demo_package','web_package','preview_package','version_identity'):
    copy('tools/release/'+name+'.py')
if qualified(os.environ):
    shutil.copy2(Path(__file__).with_name('visual.py'), stage/'visual.py')
for name in ('worker.py','gate.py'):
    shutil.copy2(Path(__file__).with_name(name),stage/name)
for name in ('sdk/version.json','sdk/windows/README.md','verification/sdk_windows_dll/run_external.py'):
    copy(name)
for name in ('verification/sdk_windows_dll/consumer','demos/windows-cpp'):
    shutil.copytree(repo/name,stage/name,ignore=shutil.ignore_patterns('__pycache__'))
# Carry portable tools from the same isolated job, no Git metadata, credentials or service configuration.
shutil.copytree(root/'tools',stage/'py',ignore=shutil.ignore_patterns('__pycache__','*.pyc'))
packages = root/'v/Lib/site-packages'
shutil.copytree(packages/'cmake/data',stage/'cmake')
shutil.copy2(root/'v/Scripts/ninja.exe',stage/'cmake/bin/ninja.exe')
request=dict(run=os.environ['GITHUB_RUN_ID'],attempt='1',workflow=os.environ['GITHUB_SHA'],revision=revision,
             build=identity['displayVersion'],parent=os.environ['PARENT_RUN'],
             dll=sha256(stage/'install/bin/axiom.dll'),adapter=sha256(stage/'adapter/axiom_windows_public_adapter_tests.exe'))
if qualified(os.environ):
    request['visual'] = True
(stage/'request.json').write_text(json.dumps(request),encoding='ascii')
with zipfile.ZipFile(root/'request.zip','x',compression=zipfile.ZIP_DEFLATED,compresslevel=1) as z:
    for f in sorted(stage.rglob('*')):
        if f.is_symlink() or f.is_junction(): raise RuntimeError('Unexpected reparse point')
        if f.is_file(): z.write(f, f.relative_to(stage).as_posix())
print('::notice::Prepared inputs '+json.dumps(request))
print('::notice::Desktop request SHA256='+sha256(root/'request.zip'))
