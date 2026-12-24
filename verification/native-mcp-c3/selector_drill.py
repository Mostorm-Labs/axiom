#!/usr/bin/env python3
"""Run an isolated native-to-TypeScript rollback using synthetic local files."""
import argparse
import copy
import json
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SELECTOR = ROOT / 'tools/axiom-cli/mcp/select_backend.py'


class Client:
    def __init__(self, command):
        self.p = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1)
        self.i = 0
        self.rpc('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {},
                                'clientInfo': {'name': 'c3-selector-drill', 'version': '1'}})
        self.p.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n')
        self.p.stdin.flush()

    def rpc(self, method, params):
        self.i += 1
        self.p.stdin.write(json.dumps({'jsonrpc': '2.0', 'id': self.i,
                                       'method': method, 'params': params}) + '\n')
        self.p.stdin.flush()
        reply = json.loads(self.p.stdout.readline())
        assert reply.get('id') == self.i and 'error' not in reply, reply
        return reply['result']

    def call(self, name, args=None):
        result = self.rpc('tools/call', {'name': name, 'arguments': args or {}})
        assert not result.get('isError'), result
        return json.loads(result['content'][0]['text'])

    def close(self):
        self.p.stdin.close()
        assert self.p.wait(timeout=10) == 0
        self.p.stdout.close()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--native-bin', type=Path, required=True)
    p.add_argument('--node', type=Path, required=True)
    p.add_argument('--typescript-server', type=Path, required=True)
    a = p.parse_args()
    with tempfile.TemporaryDirectory(prefix='axiom-c3-drill-') as temp:
        directory = Path(temp).resolve()
        fixture = json.loads((ROOT / 'tools/axiom-cli/examples/scene.json').read_text())
        (directory / 'source.axiom.json').write_text(json.dumps(fixture))
        common = [sys.executable, str(SELECTOR)]
        start = time.monotonic()
        native = Client(common + ['--backend', 'native', '--native-bin', str(a.native_bin), '--',
                                  '--directory', str(directory), '--target', 'source.axiom.json',
                                  '--output', 'saved.axiom.json'])
        try:
            tools = {t['name'] for t in native.rpc('tools/list', {})['tools']}
            assert 'render_draft' in tools
            opened = native.call('open_board')
            before = opened['scene']['objects'][0]
            after = copy.deepcopy(before)
            after['transform'][4] += 7
            patched = native.call('patch_board', {'revision': opened['revision'],
                                  'changes': [{'action': 'update', 'before': before, 'after': after}]})
            native.call('save_as', {'revision': patched['revision']})
        finally:
            native.close()
        baseline = Client(common + ['--backend', 'typescript', '--node', str(a.node),
                                    '--typescript-server', str(a.typescript_server), '--',
                                    '--directory', str(directory), '--target', 'saved.axiom.json'])
        try:
            tools = {t['name'] for t in baseline.rpc('tools/list', {})['tools']}
            assert 'render_draft' not in tools
            reopened = baseline.call('open_board')
            assert reopened['scene']['objects'][0] == after
            assert reopened['revision'] != patched['revision']
        finally:
            baseline.close()
        assert json.loads((directory / 'source.axiom.json').read_text()) == fixture
        print(json.dumps({'result': 'pass', 'workflow': 'native edit/save then TypeScript reopen',
                          'elapsedSeconds': round(time.monotonic() - start, 3)}))


if __name__ == '__main__':
    main()
