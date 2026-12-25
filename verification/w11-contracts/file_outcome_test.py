#!/usr/bin/env python3
"""Inject a cleanup failure after publication through the actual file helper."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

helper = Path(__file__).resolve().parents[2] / 'packages/axiom-mcp/src/files.py'
with tempfile.TemporaryDirectory(prefix='axiom-w11-outcome-') as directory:
    root = Path(directory)
    identity = root.stat()
    request = {'op': 'create', 'name': 'output.axiom.json', 'text': '{"version":1,"objects":[]}\n',
               'directory': directory, 'dev': str(identity.st_dev), 'ino': str(identity.st_ino)}
    injection = "import os,runpy,sys\ndef fail(*args,**kwargs): raise OSError('injected cleanup failure')\nos.unlink=fail\nrunpy.run_path(sys.argv[1],run_name='__main__')"
    result = subprocess.run([sys.executable, '-c', injection, str(helper)], input=json.dumps(request),
                            text=True, capture_output=True)
    assert result.returncode != 0, result
    assert result.stderr.strip() == 'FILE_WRITE_OUTCOME_UNKNOWN', result.stderr
    assert json.loads((root / 'output.axiom.json').read_text()) == {'version': 1, 'objects': []}
    print('PASS post-publication cleanup failure reports unknown and leaves the published file')
