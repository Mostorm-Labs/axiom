#!/usr/bin/env python3
"""Measure edit/render cycles in one real MCP server, including reuse renders."""
import argparse
import base64
import copy
import hashlib
import json
from pathlib import Path
import struct
import time
import zlib

from probe import Client, image, stats, text


def png_hash(result):
    item = next(item for item in result['content'] if item['type'] == 'image')
    assert item['mimeType'] == 'image/png'
    return hashlib.sha256(base64.b64decode(item['data'], validate=True)).hexdigest()


def pixel_hash(result, width, height):
    item = next(item for item in result['content'] if item['type'] == 'image')
    data = base64.b64decode(item['data'], validate=True)
    assert data[:8] == b'\x89PNG\r\n\x1a\n' and struct.unpack('>II', data[16:24]) == (width, height)
    assert data[24:29] == bytes([8, 6, 0, 0, 0])
    pos, chunks, ended = 8, [], False
    while pos < len(data):
        size = struct.unpack('>I', data[pos:pos + 4])[0]
        kind, payload = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + size]
        assert len(payload) == size and struct.unpack('>I', data[pos + 8 + size:pos + 12 + size])[0] == zlib.crc32(kind + payload) & 0xffffffff
        if kind == b'IDAT':
            chunks.append(payload)
        pos += 12 + size
        if kind == b'IEND':
            ended = True
            break
    assert ended and pos == len(data)
    raw = zlib.decompress(b''.join(chunks))
    stride = width * 4
    assert len(raw) == height * (stride + 1)
    previous, digest = [0] * stride, hashlib.sha256()
    for y in range(height):
        mode = raw[y * (stride + 1)]
        scan = raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)]
        row = []
        for i, byte in enumerate(scan):
            left, up, upper = (row[i - 4] if i >= 4 else 0), previous[i], (previous[i - 4] if i >= 4 else 0)
            if mode == 0: pred = 0
            elif mode == 1: pred = left
            elif mode == 2: pred = up
            elif mode == 3: pred = (left + up) // 2
            elif mode == 4:
                base = left + up - upper
                values = [left, up, upper]
                pred = values[min(range(3), key=lambda j: abs(base - values[j]))]
            else: raise AssertionError('invalid PNG filter')
            row.append((byte + pred) & 255)
        digest.update(bytes(row))
        previous = row
    return digest.hexdigest()


def run(args):
    raw = Path(args.fixture).read_bytes()
    scene = json.loads(raw)
    assert scene['objects']
    bounds = args.bounds
    width, height = int(bounds[2] - bounds[0]), int(bounds[3] - bounds[1])
    assert width > 0 and height > 0 and width == bounds[2] - bounds[0] and height == bounds[3] - bounds[1]
    started = time.perf_counter()
    client = Client(args.command, args.cwd)
    patches, reads, changed_renders, reused_renders = [], [], [], []
    generations_seen, generations_equal = 0, 0
    try:
        client.call('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {},
                                   'clientInfo': {'name': 'c1-resident-cycles', 'version': '1'}})
        client.send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})
        revision = text(client.tool('new_board'))['revision']
        changes = [{'action': 'add', 'after': obj} for obj in scene['objects']]
        revision = text(client.tool('patch_board', {'revision': revision, 'changes': changes}))['revision']
        assert text(client.tool('query_draft'))['scene'] == scene
        import_ms = (time.perf_counter() - started) * 1000
        render_args = {'bounds': bounds, 'scale': 1}
        first = client.tool('render_draft', render_args)
        first_image_ms = (time.perf_counter() - started) * 1000
        assert text(first)['revision'] == revision
        initial_image = image(first, width, height)
        initial_pixels = pixel_hash(first, width, height)
        original = copy.deepcopy(scene['objects'][0])
        current = copy.deepcopy(original)
        for iteration in range(args.iterations):
            after = copy.deepcopy(current)
            after['transform'][4] += 1 if iteration % 2 == 0 else -1
            start = time.perf_counter()
            patched = text(client.tool('patch_board', {'revision': revision, 'changes': [
                {'action': 'update', 'before': current, 'after': after}]}))
            patches.append((time.perf_counter() - start) * 1000)
            revision, current = patched['revision'], after
            start = time.perf_counter()
            read = text(client.tool('query_draft'))
            reads.append((time.perf_counter() - start) * 1000)
            expected = copy.deepcopy(scene)
            expected['objects'][0] = current
            assert read['scene'] == expected and read['revision'] == revision
            start = time.perf_counter()
            changed = client.tool('render_draft', render_args)
            changed_renders.append((time.perf_counter() - start) * 1000)
            start = time.perf_counter()
            reused = client.tool('render_draft', render_args)
            reused_renders.append((time.perf_counter() - start) * 1000)
            changed_meta, reused_meta = text(changed), text(reused)
            assert changed_meta['revision'] == reused_meta['revision'] == revision
            assert png_hash(changed) == png_hash(reused)
            if iteration == 0:
                assert png_hash(changed) != initial_image['sha256'], 'edit did not change image'
                image(changed, width, height)
            if 'runtimeGeneration' in changed_meta or 'runtimeGeneration' in reused_meta:
                assert isinstance(changed_meta.get('runtimeGeneration'), str)
                assert isinstance(reused_meta.get('runtimeGeneration'), str)
                generations_seen += 1
                generations_equal += changed_meta['runtimeGeneration'] == reused_meta['runtimeGeneration']
        # Switch boards in this same process, and distinguish actual decoded
        # pixels from PNG container metadata. Empty and original scenes differ.
        previous_revision = revision
        empty = text(client.tool('new_board'))
        assert empty['revision'] != previous_revision and empty['scene'] == {'version': 1, 'objects': []}
        client.tool('patch_board', {'revision': previous_revision, 'changes': []}, error=True)
        blank = client.tool('render_draft', render_args)
        assert text(blank)['revision'] == empty['revision']
        assert pixel_hash(blank, width, height) != initial_pixels
        restored = text(client.tool('patch_board', {'revision': empty['revision'], 'changes': changes}))
        assert restored['revision'] not in (previous_revision, empty['revision'])
        assert text(client.tool('query_draft')) == {'revision': restored['revision'], 'scene': scene}
        rerendered = client.tool('render_draft', render_args)
        assert text(rerendered)['revision'] == restored['revision']
        assert pixel_hash(rerendered, width, height) == initial_pixels
        assert Path(args.fixture).read_bytes() == raw
    finally:
        maxrss = client.close()
    return {'rounds': args.iterations, 'fixture_sha256': hashlib.sha256(raw).hexdigest(),
            'object_count': len(scene['objects']), 'import_since_launch_ms': import_ms,
            'first_image_since_launch_ms': first_image_ms, 'patch_ms': stats(patches),
            'read_ms': stats(reads), 'render_after_edit_ms': stats(changed_renders),
            'render_unchanged_ms': stats(reused_renders), 'runtime_generation_pairs': generations_seen,
            'equal_runtime_generation_pairs': generations_equal, 'maxrss_native_units': maxrss,
            'maxrss_units': 'bytes on macOS; KiB on Linux',
            'same_process_board_switch_pixels_and_revisions': 'pass',
            'scope': 'one process; per-round edit, read, changed render and unchanged render; end-to-end latencies'}


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--fixture', required=True)
    parser.add_argument('--cwd', required=True)
    parser.add_argument('--iterations', type=int, default=100)
    parser.add_argument('--bounds', nargs=4, type=float, default=[-100, -100, 1200, 1200])
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.command and args.command[0] == '--':
        args.command.pop(0)
    assert args.command and args.iterations > 0
    print(json.dumps(run(args), indent=2))
