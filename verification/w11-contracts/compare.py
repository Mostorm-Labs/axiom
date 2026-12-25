#!/usr/bin/env python3
"""Exercise the same Scene through CLI and both actual MCP stdio adapters."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]

class Peer:
    def __init__(self, command):
        self.proc = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.id = 0
        self.request('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {}, 'clientInfo': {'name': 'w11', 'version': '1'}})
        self.proc.stdin.write(json.dumps({'jsonrpc': '2.0', 'method': 'notifications/initialized'}) + '\n')
        self.proc.stdin.flush()

    def request(self, method, params):
        self.id += 1
        self.proc.stdin.write(json.dumps({'jsonrpc': '2.0', 'id': self.id, 'method': method, 'params': params}) + '\n')
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        assert line, 'adapter closed unexpectedly'
        reply = json.loads(line)
        assert reply.get('id') == self.id and 'error' not in reply, reply
        return reply['result']

    def call(self, name, arguments=None):
        return self.request('tools/call', {'name': name, 'arguments': arguments or {}})

    def close(self):
        self.proc.stdin.close()
        assert self.proc.wait(timeout=10) == 0
        self.proc.stdout.close()


def value(result):
    assert not result.get('isError'), result
    return json.loads(result['content'][0]['text'])


def error(result, code):
    assert result.get('isError') and result['content'][0]['text'] == code, result


def main():
    if len(sys.argv) != 3:
        raise SystemExit('usage: compare.py <native-cli> <typescript-server.js>')
    binary, server = map(lambda p: str(Path(p).resolve()), sys.argv[1:])
    scene = json.loads((ROOT / 'tools/axiom-cli/examples/scene.json').read_text())
    style = scene['objects'][0]['style']
    style.update(strokeEnabled=False, stroke=[0.8, 0.4, 0.2, 1], strokeWidth=7)
    with tempfile.TemporaryDirectory(prefix='axiom-w11-') as temporary:
        root = Path(temporary)
        peers = []
        try:
            for label, command in [('native', [binary, 'mcp']), ('typescript', ['node', server])]:
                directory = root / label
                directory.mkdir()
                (directory / 'board.axiom.json').write_text(json.dumps(scene))
                peers.append(Peer(command + ['--directory', str(directory), '--target', 'board.axiom.json', '--output', 'copy.axiom.json']))
            native, ts = peers
            descriptions = [{x['name']: x['description'] for x in p.request('tools/list', {})['tools']} for p in peers]
            for name in descriptions[1]:
                assert descriptions[0][name] == descriptions[1][name], name
            assert set(descriptions[0]) - set(descriptions[1]) == {'render_draft'}
            for peer, label in zip(peers, ('native', 'typescript')):
                for name, arguments in [('patch_board', {'revision': 'x', 'changes': 'bad'}),
                                        ('save_as', {'revision': 123}), ('query_draft', {'id': 123})]:
                    invalid = peer.call(name, arguments)
                    assert invalid.get('isError'), invalid
                    text = invalid['content'][0]['text']
                    assert text == 'INVALID_ARGUMENTS' if label == 'native' else text.startswith('MCP error -32602: Input validation error:'), invalid
                error(peer.call('patch_board', {'revision': 'x', 'changes': []}), 'NO_OPEN_BOARD')
            cli = subprocess.run([binary, 'scene', 'query', str(root / 'native/board.axiom.json'), '--json'], text=True, capture_output=True, check=True)
            cli_value = json.loads(cli.stdout)
            for peer, label in zip(peers, ('native', 'typescript')):
                opened = value(peer.call('open_board'))
                assert opened['scene'] == scene
                assert value(peer.call('query_board')) == scene
                assert value(peer.call('query_draft'))['scene'] == scene
                invalid = peer.call('patch_board', {'revision': opened['revision'], 'changes': 'bad'})
                assert invalid.get('isError')
                assert invalid['content'][0]['text'] == 'INVALID_ARGUMENTS' if label == 'native' else invalid['content'][0]['text'].startswith('MCP error -32602: Input validation error:')
                error(peer.call('patch_board', {'revision': 'foreign', 'changes': []}), 'STALE')
                same = value(peer.call('patch_board', {'revision': opened['revision'], 'changes': [{'action': 'add', 'after': scene['objects'][0]}]}))
                assert same['results'][0]['status'] == 'alreadyApplied'
                different = copy.deepcopy(scene['objects'][0])
                different['style']['strokeWidth'] = 11
                error(peer.call('patch_board', {'revision': opened['revision'], 'changes': [{'action': 'add', 'after': different}]}), 'CONFLICT')
                assert value(peer.call('save_as', {'revision': opened['revision']}))['status'] == 'saved'
                assert json.loads((root / label / 'copy.axiom.json').read_text()) == scene
                error(peer.call('save_as', {'revision': opened['revision']}), 'OUTPUT_EXISTS')
                for content, expected in [(b'\xff', 'INVALID_JSON'), (b'{"version":1,"version":1,"objects":[]}', 'DUPLICATE_KEY')]:
                    (root / label / 'board.axiom.json').write_bytes(content)
                    error(peer.call('open_board'), expected)
                assert value(peer.call('query_draft'))['scene'] == scene
            assert scene['objects'][0] in (cli_value if isinstance(cli_value, list) else cli_value.get('objects', [])), cli_value
            print('PASS CLI and both MCP adapters: descriptions, draft round trip, stale, duplicate output and invalid JSON')
        finally:
            for peer in peers:
                peer.close()

if __name__ == '__main__':
    main()
