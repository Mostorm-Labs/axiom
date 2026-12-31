"""Fixed CI-01 product paths. Never accept a fixture, caller path or payload."""
import hashlib
import os
from pathlib import Path
import re

from autosign import check_image, regular
from ci01 import qualified


def digest(data):
    return hashlib.sha256(data).hexdigest()


def products(root, repo):
    e = os.environ
    if e.get('GITHUB_JOB') == 'build-windows':
        import runpy
        workspace = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'tools/release/windows_work_root.py'))['directory']()
    else:
        workspace = None
    if (not qualified(e) or not re.fullmatch('[a-fA-F0-9]{64}', e.get('AXIOM_RUN_SIGNER_DIGEST', ''))
            or root != (workspace if workspace is not None else Path(e['RUNNER_TEMP']))/('sdk-'+e['GITHUB_RUN_ID'])
            or repo != (workspace if workspace is not None else Path(e['GITHUB_WORKSPACE']))/('w'+e['GITHUB_RUN_ID'])
            or any(p.resolve() != p for p in (root, repo, root/'product'))):
        raise ValueError('Unexpected product scope')
    return {'EXE': repo/'out/b/demo/axiom_example.exe', 'DLL': root/'packet/install/bin/axiom.dll'}


def process(root, repo, tested, action, receipts=None):
    paths = products(root, repo)
    if action not in ('prepare', 'EXE', 'DLL', 'commit'):
        raise ValueError('Unknown action')
    pending = {}
    for kind, path in paths.items():
        regular(path)
        data = path.read_bytes()
        if digest(data) != tested[path.name]:
            raise ValueError('Desktop input changed')
        check_image(data, None, kind == 'DLL')
        work = root/'product'/kind/'autosign'
        staged = work/path.name
        if action == 'prepare':
            work.mkdir(parents=True)
            with staged.open('xb') as stream:
                stream.write(data)
            continue
        regular(staged)
        if staged.read_bytes() != data:
            raise ValueError('Staged input changed')
        if action not in (kind, 'commit'):
            continue
        queue = work/'private/all_files'
        output = queue/path.name
        if queue.resolve() != queue or set(queue.iterdir()) != {output}:
            raise ValueError('Queue mismatch')
        regular(output)
        signed = output.read_bytes()
        check_image(data, signed, kind == 'DLL')
        if action == kind:
            return digest(signed)
        if digest(signed) != receipts[kind]:
            raise ValueError('Verified bytes changed')
        pending[path] = (data, signed)
    if action == 'prepare':
        return ' '.join(tested[p.name] for p in paths.values())
    # Both receipts and both images must match before the first write.
    written = []
    try:
        for path, (original, signed) in pending.items():
            regular(path)
            if path.read_bytes() != original:
                raise ValueError('Input changed before writeback')
            written.append(path)
            path.write_bytes(signed)
            if path.read_bytes() != signed:
                raise ValueError('Writeback mismatch')
    except Exception:
        for path in reversed(written):
            regular(path)
            path.write_bytes(pending[path][0])
        raise
