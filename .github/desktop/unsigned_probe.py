"""Build an inert diagnostic payload and report bounded stages through the real response slot."""
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import sys
import zipfile


def prepare(root, scripts, run, sha):
    tools = root/'runtime'/'EXE'/'tools'  # New-FixturePython -Kind EXE
    if tools.is_symlink() or tools.is_junction() or not (tools/'python.exe').is_file():
        raise ValueError('missing or redirected runtime')
    request = dict(run=run, parent=run, attempt='1', workflow=sha, revision=sha, visual=True)
    with zipfile.ZipFile(root/'request.zip', 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=1) as z:
        z.writestr('request.json', json.dumps(request))
        z.write(scripts/'unsigned_probe.py', 'worker.py')
        z.write(scripts/'worker.py', 'consumer.py')
        z.writestr('probe.txt', 'unsigned')
        for path in sorted(tools.rglob('*')):
            if path.is_symlink() or path.is_junction():
                raise ValueError('unexpected runtime link')
            if path.is_file() and '__pycache__' not in path.parts and path.suffix != '.pyc':
                z.write(path, 'py/'+path.relative_to(tools).as_posix())


def consume(root, packet, pin):
    request = json.loads((root/'request.json').read_bytes())
    def record(stage):
        data = dict(run=request['run'], sha=request['revision'], packet=pin, stage=stage)
        with (packet.parent/'response.json').open('r+b') as out:
            out.write(json.dumps(data).encode('ascii'))
            out.truncate()
    record('response')
    with (root.parent/'request.zip').open('rb') as stream:
        if hashlib.file_digest(stream,'sha256').hexdigest() != pin.lower():
            return 1
    if (root/'probe.txt').read_bytes() != b'unsigned' or sys.version_info[:3] != (3,12,10):
        return 1
    record('desktop')
    # Use the real consumer's session test only. No SDK binaries or application.
    if runpy.run_path(str(root/'consumer.py'))['session']() != 1:
        return 1
    record('compiler')
    if '14.51.' not in (shutil.which('cl.exe') or ''):
        return 1
    record('complete')
    return 0


if __name__ == '__main__':
    if Path(__file__).name == 'worker.py':
        sys.exit(consume(Path.cwd(), Path(os.environ['AX_PACKET']), os.environ['AX_SHA']))
    prepare(Path.cwd(), Path(__file__).resolve().parent, os.environ['GITHUB_RUN_ID'], os.environ['GITHUB_SHA'])
