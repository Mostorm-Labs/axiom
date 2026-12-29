"""Consume a completed local desktop round. Only service-owned files may be signed."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import xml.etree.ElementTree as ET
import zipfile

from product import process
from gate import check_tests

repo = Path.cwd()
sys.path.insert(0, str(repo))
from tools.release.build_preview import check_windows_consumers
from ci01 import qualified
from tools.release.consumer_package import package
from tools.release.local_delivery import verify_windows_payloads
from tools.release.preview_package import sha256
from tools.release.version_identity import read_identity


def finish(phase, action):
    if not qualified(os.environ) or phase not in ('unsigned', 'signed'):
        raise ValueError('Unexpected desktop release')
    root = Path(os.environ['ROOT'])
    packet = root / 'request.zip'
    stage = root / 'packet'
    build = repo / 'out/b'
    evidence = build / phase
    check_tests(ET.parse(evidence/'desktop.xml').getroot(), {'SDKWindowsPublicAdapter'})
    revision = os.environ['GITHUB_SHA']
    version = read_identity(repo)['displayVersion']
    dll = stage/'install/bin/axiom.dll'
    demo = build/'demo'
    exe = demo/'axiom_example.exe'
    archives = [stage/'packages'/name for name in ('axiom-sdk-windows.zip', 'axiom-demo-windows.zip')]
    if sha256(packet) != os.environ['PACKET_SHA'].lower():
        raise ValueError('Desktop packet changed')
    with zipfile.ZipFile(packet) as z:
        request = json.loads(z.read('request.json'))
        if (request.get('visual') is not True or request['revision'] != revision or request['build'] != version
                or request['run'] != os.environ['GITHUB_RUN_ID'] or request['dll'] != sha256(dll)):
            raise ValueError('Wrong visual test request')
        digests = {}
        for path in archives:
            with z.open('packages/' + path.name) as stream:
                digests[path.name] = hashlib.file_digest(stream, 'sha256').hexdigest()
    tested = {dll.name:request['dll'], exe.name:sha256(exe)}
    check_windows_consumers(evidence, archives, digests, tested[dll.name], revision, version)
    with zipfile.ZipFile(archives[1]) as z:
        if z.namelist().count(exe.name) != 1 or hashlib.sha256(z.read(exe.name)).hexdigest() != tested[exe.name]:
            raise ValueError('Desktop executable changed')
    print(f'::notice::{phase} window draw/undo/redo passed, DLL {sha256(dll)}, EXE {sha256(exe)}')
    if phase == 'unsigned':
        receipts = {kind:os.environ.get('VERIFIED_'+kind) for kind in ('EXE','DLL')}
        result = process(root, repo, tested, action, receipts)
        if action != 'commit':
            print(result)
            return
        signed = {path.name:sha256(path) for path in (dll, exe)}
        if signed != {exe.name: receipts['EXE'], dll.name: receipts['DLL']}:
            raise ValueError('Signed pair changed')
        shutil.copy2(dll, demo/'axiom.dll')
        shutil.rmtree(stage/'packages')
        package('windows', stage/'install', demo, repo, stage/'packages', revision)
        verify_windows_payloads('windows', {a.name:a for a in archives})
        for archive, members in zip(archives, [('bin/axiom.dll',), ('axiom.dll', exe.name)], strict=True):
            with zipfile.ZipFile(archive) as z:
                for name in members:
                    if hashlib.sha256(z.read(name)).hexdigest() != signed[Path(name).name]:
                        raise ValueError('Wrong timestamped payload')
        (build/'signed-digests.json').write_text(json.dumps({a.name:sha256(a) for a in archives}))
        request = stage/'request.json'
        data = json.loads(request.read_text())
        data['dll'] = sha256(dll)
        request.write_text(json.dumps(data), encoding='ascii')
        packet.unlink()
        with zipfile.ZipFile(packet, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=1) as z:
            for path in sorted(stage.rglob('*')):
                if path.is_symlink() or path.is_junction():
                    raise ValueError('Unexpected reparse point')
                if path.is_file():
                    z.write(path, path.relative_to(stage).as_posix())
        print('committed')
    else:
        verify_windows_payloads('windows', {a.name:a for a in archives})
        if digests != json.loads((build/'signed-digests.json').read_text()):
            raise ValueError('Signed archives changed after timestamp verification')
        shutil.copytree(stage/'packages', root/'packages')
        shutil.copy2(evidence/'windows-consumers.json', build/'windows-consumers.json')
        print('::notice::Signed install and both ZIP consumers verified with pinned signer and timestamp')


if __name__ == '__main__':
    try:
        finish(sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else None)
    except Exception:
        raise SystemExit('Desktop batch processing failed') from None
