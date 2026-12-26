#!/usr/bin/env python3
"""Inject a cleanup failure after publication through the actual file helper."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

helper = (Path(sys.argv[1]).resolve(strict=True) if len(sys.argv) > 1 else
          Path(__file__).resolve().parents[2] / 'packages/axiom-mcp/src/files.py')
with tempfile.TemporaryDirectory(prefix='axiom-w11-outcome-') as directory:
    root = Path(directory)
    identity = root.stat()
    request = {'op': 'create', 'name': 'output.axiom.json', 'text': '{"version":1,"objects":[]}\n',
               'directory': directory, 'dev': str(identity.st_dev), 'ino': str(identity.st_ino)}
    injection = "import os,runpy,sys\ndef fail(*args,**kwargs): raise OSError('injected cleanup failure')\nos.unlink=fail\nrunpy.run_path(sys.argv[1],run_name='__main__')"
    if os.name == 'nt':
        # A successful Windows rename consumes the temporary name. Inject a
        # failing close after that real rename, never a second publication.
        stamp = subprocess.run([sys.executable, '-I', '-S', '-B', str(helper)], capture_output=True,
                               input=json.dumps(dict(request, op='identify')), text=True, check=True)
        request.update(json.loads(stamp.stdout))
        injection = """
import os,runpy,sys
sys.path.insert(0,os.path.dirname(sys.argv[1]))
import windows_files as win
publish, close = win.publish, win.close
def fail(handle):
    close(handle)
    win.close = close
    raise OSError('injected close failure')
def after_publish(*args):
    publish(*args)
    win.close = fail
win.publish = after_publish
runpy.run_path(sys.argv[1],run_name='__main__')
"""
    result = subprocess.run([sys.executable, '-B', '-c', injection, str(helper)], input=json.dumps(request),
                            text=True, capture_output=True)
    assert result.returncode != 0, result
    assert result.stderr.strip() == 'FILE_WRITE_OUTCOME_UNKNOWN', result.stderr
    assert json.loads((root / 'output.axiom.json').read_text()) == {'version': 1, 'objects': []}
    print('PASS post-publication cleanup failure reports unknown and leaves the published file')
