#!/usr/bin/env python3
"""Assemble and extract an unqualified test package; exercise five CLI entry points."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile


def run(*args, **kw):
    return subprocess.run(args, check=True, capture_output=True, **kw)


def sha(data): return hashlib.sha256(data).hexdigest()


def main(args):
    dest = Path(args.output).resolve()
    dest.mkdir(parents=True, exist_ok=False)
    stage = dest/'stage'/'axiom-c0'
    stage.parent.mkdir()
    run('/usr/bin/ditto', str(Path(args.sdk).resolve()), str(stage))
    (stage/'bin').mkdir()
    shutil.copy2(args.binary, stage/'bin/axiom')
    run('/usr/bin/codesign', '--force', '--sign', '-', str(stage/'bin/axiom'))
    for item in (stage/'bin/axiom',stage/'lib/axiom.framework'):
        run('/usr/bin/codesign','--verify','--strict','--all-architectures',str(item))
    archive = dest/'axiom-c0-unqualified.zip'
    run('/usr/bin/ditto','-c','-k','--sequesterRsrc','--keepParent',str(stage),str(archive))
    extracted = dest/'extracted'
    run('/usr/bin/ditto','-x','-k',str(archive),str(extracted))
    root = extracted/'axiom-c0'
    exe = (root/'bin/axiom').resolve()
    for item in (exe,root/'lib/axiom.framework'):
        run('/usr/bin/codesign','--verify','--strict','--all-architectures',str(item))
    manifest = json.loads((root/'native-manifest.json').read_text())
    assert manifest['source_revision'] == 'e2a74e611669b8bd5e34c6d8173e77f91807a6de'
    for name, digest in manifest['files'].items():
        assert sha((root/name).read_bytes()) == digest, name
    with zipfile.ZipFile(archive) as z:
        assert all('christmas' not in name.lower() for name in z.namelist())
    assert (root/'lib/axiom.framework/Versions/Current').is_symlink()
    assert (root/'lib/axiom.framework/axiom').is_symlink()
    assert sha((stage/'lib/axiom.framework/Versions/A/axiom').read_bytes()) == sha((root/'lib/axiom.framework/Versions/A/axiom').read_bytes())
    profile = f'(version 1)(allow default)(deny network*)(deny process-exec)(allow process-exec (literal "{exe}"))'
    denied = subprocess.run(['/usr/bin/sandbox-exec','-p',profile,'/usr/bin/true'],capture_output=True)
    assert denied.returncode != 0, 'process sandbox probe did not deny execution'
    python = str(Path(sys.executable).resolve())
    network_profile = '(version 1)(allow default)(deny network*)'
    network_probe = subprocess.run(['/usr/bin/sandbox-exec','-p',network_profile,python,'-c',
        'import socket; s=socket.socket(); s.bind(("127.0.0.1",0))'],capture_output=True)
    assert network_probe.returncode != 0 and b'PermissionError' in network_probe.stderr, 'network denial probe failed'
    env = {'PATH':'/usr/bin:/bin','HOME':str(dest),'TMPDIR':str(dest),'LANG':'C'}
    def cli(*argv, input=None):
        return run('/usr/bin/sandbox-exec','-p',profile,str(exe),'scene',*map(str,argv),
                   input=input, env=env, cwd=dest).stdout
    fixture = Path(args.fixture).read_bytes()
    scene = json.loads(fixture)
    assert len(scene['objects']) == 325
    empty = dest/'empty.json'
    cli('new','--output',empty)
    assert json.loads(empty.read_bytes()) == {'version':1,'objects':[]}
    cli('validate','-', '--json', input=fixture)
    query = json.loads(cli('query','-','--json',input=fixture))
    assert query['ok'] and query['objects'] == scene['objects']
    before = scene['objects'][0]
    after = json.loads(json.dumps(before)); after['transform'][4] += 1
    changes = dest/'changes.json'
    changes.write_text(json.dumps([{'action':'update','before':before,'after':after}]))
    changed = dest/'changed.json'
    cli('patch','-','--changes',changes,'--output',changed,input=fixture)
    expected = dict(scene); expected['objects'] = [after,*scene['objects'][1:]]
    assert json.loads(changed.read_bytes()) == expected
    bounds = '-100,-100,1200,1200'
    original_png = cli('render','-','--bounds',bounds,'--output','-',input=fixture)
    changed_png = cli('render',changed,'--bounds',bounds,'--output','-')
    assert original_png.startswith(b'\x89PNG\r\n\x1a\n') and changed_png.startswith(b'\x89PNG\r\n\x1a\n')
    assert original_png != changed_png
    assert Path(args.fixture).read_bytes() == fixture
    result = {'root':str(root), 'archive':str(archive), 'archive_bytes':archive.stat().st_size,
              'archive_sha256':sha(archive.read_bytes()), 'binary_bytes':exe.stat().st_size,
              'binary_sha256':sha(exe.read_bytes()),'framework_bytes':(root/'lib/axiom.framework/Versions/A/axiom').stat().st_size,
              'fixture_sha256':sha(fixture), 'before_png_sha256':sha(original_png),
              'after_png_sha256':sha(changed_png), 'five_cli_commands':'pass',
              'sandbox_denies_child_execution':'pass','sandbox_profile':profile,
              'sandbox_denies_network_bind':'pass', 'signatures':'ad hoc CLI and strict verified SDK'}
    print(json.dumps(result,indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--sdk',required=True)
    parser.add_argument('--binary',required=True)
    parser.add_argument('--fixture',required=True)
    parser.add_argument('--output',required=True)
    main(parser.parse_args())
