"""One-shot native Windows verification. Split the fixed gate at the interactive test."""
import json
import os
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

revision = 'b50709eb54eb6049ec5739fe364f78d89b2953c8'
root = Path(os.environ['ROOT'])
stage = root / 'packet'
build = repo / 'out/b'
gui = 'SDKWindowsPublicAdapter'
original = preview.run


class Built(Exception):
    pass


def service_run(args, env):
    if args[0] != 'ctest':
        return original(args, env)
    # Derive the set from the unmodified, revision-pinned release command.
    expression = args[args.index('-R') + 1]
    if not expression.startswith('^(') or not expression.endswith(')$'):
        raise ValueError('Unexpected CTest selector')
    tests = set(expression[2:-2].split('|'))
    if gui not in tests or len(tests) != 34:
        raise ValueError('Unexpected native suite')
    only = json.loads(subprocess.check_output(['ctest','--test-dir',str(build),'-R','^'+gui+'$','--show-only=json-v1'],env=env))
    entry, = only['tests']
    test = Path(entry['command'][0])
    if (entry['name'] != gui or len(entry['command']) != 1 or test.name != 'axiom_windows_public_adapter_tests.exe'
            or not test.resolve().is_relative_to(build)):
        raise ValueError('Unexpected desktop test')
    original([*args, '-E','^'+gui+'$'],env)
    check_tests(ET.parse(args[args.index('--output-junit')+1]).getroot(),tests-{gui})
    print('::notice::Service CTest 33/33, desktop case pending')
    original([build/'runtime/semantic/tests/axiom_fc08_section_codec_tests.exe'],env)
    print('::notice::FC08 codec passed')
    prefix = stage / 'install'
    original(['cmake','--install',build,'--component','AxiomSDK','--prefix',prefix],env)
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
    raise Built()


if os.environ['RUNNER_NAME'] != 'windows-ci-02' or os.environ['GITHUB_RUN_ATTEMPT']!='1':
    raise RuntimeError('Unexpected runner or attempt')
preview.run = service_run
try:
    preview.main()
except Built:
    pass
else:
    raise RuntimeError('Expected the desktop handoff')

def copy(rel):
    dest = stage / rel
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copy2(repo/rel,dest)

for name in ('consumer_package','demo_package','web_package','preview_package','android_host','version_identity'):
    copy('tools/release/'+name+'.py')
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
             dll=sha256(stage/'install/bin/axiom.dll'),adapter=sha256(stage/'adapter/axiom_windows_public_adapter_tests.exe'))
(stage/'request.json').write_text(json.dumps(request),encoding='ascii')
with zipfile.ZipFile(root/'request.zip','x',compression=zipfile.ZIP_DEFLATED,compresslevel=1) as z:
    for f in sorted(stage.rglob('*')):
        if f.is_symlink() or f.is_junction(): raise RuntimeError('Unexpected reparse point')
        if f.is_file(): z.write(f, f.relative_to(stage).as_posix())
print('::notice::Prepared inputs '+json.dumps(request))
print('::notice::Desktop request SHA256='+sha256(root/'request.zip'))
