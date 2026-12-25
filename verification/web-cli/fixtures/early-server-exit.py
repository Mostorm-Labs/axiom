#!/usr/bin/env python3
"""Test-only Python replacement: exit when Chrome requests the SDK module."""
import http.server
import json
import os
import runpy
import sys
import time

original = http.server.SimpleHTTPRequestHandler.do_GET


def do_get(self):
    if self.path.split('?', 1)[0] == '/sdk/axiom.mjs':
        print('AXIOM_TRACE ' + json.dumps({'time': round(time.time() * 1000),
              'event': 'fixture_exit', 'path': '/sdk/axiom.mjs'}), file=sys.stderr, flush=True)
        os._exit(23)
    return original(self)


http.server.SimpleHTTPRequestHandler.do_GET = do_get
# Match Python's -u script invocation from browser.test.mjs.
assert sys.argv[1] == '-u'
sys.argv = sys.argv[2:]
runpy.run_path(sys.argv[0], run_name='__main__')
