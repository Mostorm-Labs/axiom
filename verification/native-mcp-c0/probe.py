#!/usr/bin/env python3
"""Independent JSON-RPC client; test driver only, not an MCP runtime dependency."""
import argparse
import base64
import copy
import hashlib
import json
import math
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import tempfile
import time
import zlib


class Client:
    def __init__(self, command, cwd):
        self.err = tempfile.TemporaryFile()
        self.p = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=self.err, cwd=cwd, bufsize=0)
        self.buf = b''
        self.next_id = 0

    def send(self, obj):
        self.p.stdin.write(json.dumps(obj, separators=(',', ':')).encode() + b'\n')

    def read(self, timeout=120):
        deadline = time.monotonic() + timeout
        while b'\n' not in self.buf:
            ready, _, _ = select.select([self.p.stdout], [], [], max(0, deadline-time.monotonic()))
            if not ready:
                raise TimeoutError('server response timed out')
            chunk = os.read(self.p.stdout.fileno(), 65536)
            if not chunk:
                raise RuntimeError('server closed stdout')
            self.buf += chunk
        line, self.buf = self.buf.split(b'\n', 1)
        return json.loads(line)

    def call(self, method, params=None):
        self.next_id += 1
        ident = self.next_id
        self.send({'jsonrpc': '2.0', 'id': ident, 'method': method, 'params': params or {}})
        result = self.read()
        assert result.get('jsonrpc') == '2.0' and result.get('id') == ident, result
        assert 'error' not in result, result
        return result['result']

    def tool(self, name, args=None, error=False):
        result = self.call('tools/call', {'name': name, 'arguments': args or {}})
        assert bool(result.get('isError', False)) == error, result
        return result

    def close(self):
        self.p.stdin.close()
        _, status, usage = os.wait4(self.p.pid, 0)
        self.p.returncode = os.waitstatus_to_exitcode(status)
        self.err.seek(0)
        diagnostic = self.err.read().decode(errors='replace')[-4000:]
        self.err.close()
        assert self.p.returncode == 0, (self.p.returncode, diagnostic)
        return usage.ru_maxrss


def text(result):
    return json.loads(result['content'][0]['text'])


def stats(samples):
    return {'count': len(samples), 'first_ms': samples[0],
            'p50_ms': sorted(samples)[math.ceil(.5*len(samples))-1],
            'p95_ms': sorted(samples)[math.ceil(.95*len(samples))-1],
            'min_ms': min(samples), 'max_ms': max(samples)}


def image(result, width, height):
    meta = text(result)
    item = next(x for x in result['content'] if x['type'] == 'image')
    assert item['mimeType'] == 'image/png' and meta['mimeType'] == 'image/png'
    data = base64.b64decode(item['data'], validate=True)
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    assert struct.unpack('>II', data[16:24]) == (width, height)
    assert (meta['width'], meta['height']) == (width, height)
    assert data[24:29] == bytes([8, 6, 0, 0, 0]), 'expected RGBA8 PNG'
    p, blocks, ended = 8, [], False
    while p < len(data):
        n = struct.unpack('>I', data[p:p+4])[0]
        typ, payload = data[p+4:p+8], data[p+8:p+8+n]
        assert len(payload) == n and struct.unpack('>I', data[p+8+n:p+12+n])[0] == zlib.crc32(typ+payload) & 0xffffffff
        if typ == b'IDAT': blocks.append(payload)
        p += n+12
        if typ == b'IEND': ended = True; break
    assert ended and p == len(data)
    raw = zlib.decompress(b''.join(blocks))
    stride = width * 4
    assert len(raw) == height * (stride+1)
    previous, colors = [0]*stride, set()
    for y in range(height):
        mode = raw[y*(stride+1)]
        scan = raw[y*(stride+1)+1:(y+1)*(stride+1)]
        row = []
        for i, byte in enumerate(scan):
            left, up, upper = (row[i-4] if i >= 4 else 0), previous[i], (previous[i-4] if i >= 4 else 0)
            if mode == 0: pred = 0
            elif mode == 1: pred = left
            elif mode == 2: pred = up
            elif mode == 3: pred = (left+up)//2
            elif mode == 4:
                base = left+up-upper
                values = [left,up,upper]
                pred = values[min(range(3),key=lambda j:abs(base-values[j]))]
            else: raise AssertionError('invalid PNG filter')
            row.append((byte+pred)&255)
        colors.update(tuple(row[i:i+4]) for i in range(0,stride,4))
        previous = row
    assert len(colors) > 20, 'image has insufficient color variation'
    return {'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest(), 'distinct_colors':len(colors)}


def run(args):
    fixture = Path(args.fixture).read_bytes()
    scene = json.loads(fixture)
    assert len(scene['objects']) == 325
    assert sum(o['kind'] == 'shape' for o in scene['objects']) == 309
    assert sum(o['kind'] == 'roundStroke' for o in scene['objects']) == 16
    start = time.perf_counter()
    client = Client(args.command, args.cwd)
    try:
        hello = client.call('initialize', {'protocolVersion':'2025-03-26', 'capabilities':{},
                                         'clientInfo':{'name':'c0-independent-python','version':'1'}})
        assert hello['protocolVersion'] in ('2025-03-26', '2024-11-05', '2025-06-18')
        client.send({'jsonrpc':'2.0','method':'notifications/initialized'})
        names = {x['name'] for x in client.call('tools/list')['tools']}
        assert {'new_board','query_draft','patch_board'} <= names
        new = text(client.tool('new_board'))
        revision = new['revision']
        changes = [{'action':'add','after':obj} for obj in scene['objects']]
        imported = text(client.tool('patch_board', {'revision':revision, 'changes':changes}))
        revision = imported['revision']
        assert all(x['status'] == 'applied' for x in imported['results'])
        actual = text(client.tool('query_draft'))
        assert actual['scene'] == scene and actual['revision'] == revision
        setup_ms = (time.perf_counter()-start)*1000
        client.tool('patch_board', {'revision':'stale', 'changes':[]}, error=True)
        assert text(client.tool('query_draft'))['scene'] == scene
        client.tool('patch_board', {'revision':revision, 'changes':[{'action':'update',
            'before':scene['objects'][0], 'after':{'id':'invalid'}}]}, error=True)
        recovery = text(client.tool('query_draft'))
        assert recovery['scene'] == scene and recovery['revision'] == revision
        original = copy.deepcopy(scene['objects'][0])
        staged = copy.deepcopy(original)
        staged['transform'][4] += 2
        conflicting = copy.deepcopy(original)
        conflicting['transform'][4] += 3
        client.tool('patch_board', {'revision':revision, 'changes':[
            {'action':'update','before':original,'after':staged},
            {'action':'update','before':original,'after':conflicting}]}, error=True)
        recovery = text(client.tool('query_draft'))
        assert recovery['scene'] == scene and recovery['revision'] == revision
        before_png = None
        if args.render:
            client.tool('render_draft', {'bounds':[0,0,0,1]}, error=True)
            assert text(client.tool('query_draft')) == recovery
            result = client.tool('render_draft', {'bounds':[-100,-100,1200,1200], 'scale':1})
            first_image_since_launch_ms = (time.perf_counter()-start)*1000
            assert text(result)['revision'] == revision
            before_png = image(result, 1300, 1300)
        current = copy.deepcopy(original)
        current['transform'][4] += 1
        result = text(client.tool('patch_board', {'revision':revision,
            'changes':[{'action':'update','before':original,'after':current}]}))
        revision = result['revision']
        samples = []
        for i in range(args.iterations):
            after = copy.deepcopy(current)
            after['transform'][4] += 1 if i % 2 == 0 else -1
            t = time.perf_counter()
            result = text(client.tool('patch_board', {'revision':revision,
                'changes':[{'action':'update','before':current,'after':after}]}))
            samples.append((time.perf_counter()-t)*1000)
            revision, current = result['revision'], after
        expected = copy.deepcopy(scene)
        expected['objects'][0] = current
        assert text(client.tool('query_draft'))['scene'] == expected
        output = {'fixture_sha256':hashlib.sha256(fixture).hexdigest(), 'objects':325,
                  'setup_and_import_ms':setup_ms, 'patch_ms':stats(samples),
                  'stale_recovery':'pass', 'render':'unavailable'}
        if args.render:
            renders = []
            png = None
            for _ in range(args.iterations):
                t = time.perf_counter()
                result = client.tool('render_draft', {'bounds':[-100,-100,1200,1200], 'scale':1})
                renders.append((time.perf_counter()-t)*1000)
                if png is None:
                    png = image(result, 1300, 1300)
                else:
                    raw_png = base64.b64decode(next(x for x in result['content'] if x['type'] == 'image')['data'], validate=True)
                    assert hashlib.sha256(raw_png).hexdigest() == png['sha256']
                assert text(result)['revision'] == revision
            assert before_png['sha256'] != png['sha256'], 'edit did not change rendered image'
            final = text(client.tool('query_draft'))
            assert final['scene'] == expected and final['revision'] == revision
            output['render'] = {'latency_ms':stats(renders), 'first_image_since_launch_ms':first_image_since_launch_ms,
                                'before_png':before_png, 'after_png':png}
        assert Path(args.fixture).read_bytes() == fixture
    finally:
        maxrss = client.close()
    output['maxrss_native_units'] = maxrss
    output['maxrss_units'] = 'bytes on macOS; KiB on Linux'
    return output


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--fixture', required=True)
    parser.add_argument('--cwd', required=True)
    parser.add_argument('--iterations', type=int, default=100)
    parser.add_argument('--render', action='store_true')
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.command and args.command[0] == '--': args.command.pop(0)
    assert args.command and args.iterations > 0
    print(json.dumps(run(args), indent=2))
