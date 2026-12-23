#!/usr/bin/env python3
"""Exercise independently authorized files via real MCP stdio on macOS.

Only synthetic input is appropriate: every output is a temporary file. The
server is restarted each round because save_as intentionally cannot replace an
existing output. Timings include JSON-RPC transport and are not product SLAs.
"""
import argparse
import base64
import copy
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import time

from probe import Client, image, stats, text


def run(binary, fixture, iterations):
    binary = Path(binary).resolve(strict=True)
    scene = json.loads(Path(fixture).read_bytes())
    original = scene['objects'][0]
    changed = copy.deepcopy(original)
    changed['transform'][4] += 1
    expected = copy.deepcopy(scene)
    expected['objects'][0] = changed
    reads, writes, renders, first_images, memory = [], [], [], [], []
    with tempfile.TemporaryDirectory(prefix='画布-c1-') as directory:
        directory = Path(directory).resolve()
        source = directory / 'input.axiom.json'
        source_bytes = json.dumps(scene, ensure_ascii=False).encode('utf-8')
        source.write_bytes(source_bytes)
        profile = f'(version 1)(allow default)(deny network*)(deny process-exec)(allow process-exec (literal "{binary}"))'
        assert subprocess.run(['/usr/bin/sandbox-exec', '-p', profile, '/usr/bin/true'],
                              capture_output=True).returncode != 0, 'process sandbox probe failed'
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            listener.listen()
            port = str(listener.getsockname()[1])
            network = '(version 1)(allow default)(deny network*)'
            allowed = subprocess.run(['/usr/bin/nc', '-z', '-w', '1', '127.0.0.1', port], capture_output=True)
            denied = subprocess.run(['/usr/bin/sandbox-exec', '-p', network, '/usr/bin/nc', '-z', '-w', '1',
                                     '127.0.0.1', port], capture_output=True)
            assert allowed.returncode == 0 and denied.returncode != 0, 'network sandbox probe failed'
        reference_png = None
        for iteration in range(iterations):
            output = directory / f'output-{iteration}.axiom.json'
            command = ['/usr/bin/sandbox-exec', '-p', profile, str(binary), 'mcp',
                       '--directory', str(directory), '--target', source.name, '--output', output.name]
            launched = time.perf_counter()
            client = Client(command, directory)
            try:
                client.call('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {},
                                           'clientInfo': {'name': 'c1-file-cycles', 'version': '1'}})
                client.send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})
                start = time.perf_counter()
                opened = text(client.tool('open_board'))
                reads.append((time.perf_counter() - start) * 1000)
                assert opened['scene'] == scene
                assert opened['sourceVersion'] == hashlib.sha256(source_bytes).hexdigest()
                assert text(client.tool('check_source', {'sourceVersion': opened['sourceVersion']}))['matches']
                if iteration == 0:
                    source.write_bytes(source_bytes + b'\n')
                    assert not text(client.tool('check_source', {'sourceVersion': opened['sourceVersion']}))['matches']
                    try:
                        source.write_bytes(b'{"version":1,"objects":[')
                        client.tool('open_board', error=True)
                        retained = text(client.tool('query_draft'))
                        assert retained['scene'] == opened['scene'] and retained['revision'] == opened['revision']
                    finally:
                        source.write_bytes(source_bytes)
                client.tool('save_as', {'revision': 'stale'}, error=True)
                assert not output.exists()
                patched = text(client.tool('patch_board', {'revision': opened['revision'], 'changes': [
                    {'action': 'update', 'before': original, 'after': changed}]}))
                assert text(client.tool('query_draft'))['scene'] == expected
                start = time.perf_counter()
                rendered = client.tool('render_draft', {'bounds': [0, 0, 320, 180], 'scale': 1})
                renders.append((time.perf_counter() - start) * 1000)
                first_images.append((time.perf_counter() - launched) * 1000)
                assert text(rendered)['revision'] == patched['revision']
                if iteration == 0:
                    reference_png = image(rendered, 320, 180)['sha256']
                else:
                    item = next(item for item in rendered['content'] if item['type'] == 'image')
                    assert item['mimeType'] == 'image/png'
                    assert hashlib.sha256(base64.b64decode(item['data'], validate=True)).hexdigest() == reference_png
                start = time.perf_counter()
                client.tool('save_as', {'revision': patched['revision']})
                writes.append((time.perf_counter() - start) * 1000)
                assert json.loads(output.read_bytes()) == expected
                client.tool('save_as', {'revision': patched['revision']}, error=True)
                assert json.loads(output.read_bytes()) == expected and source.read_bytes() == source_bytes
            finally:
                memory.append(client.close())
        # Verify the written format with the separately exposed CLI consumer.
        subprocess.run(['/usr/bin/sandbox-exec', '-p', profile, str(binary), 'scene', 'validate',
                        str(output), '--json'], cwd=directory, check=True, capture_output=True)
    return {'rounds': iterations, 'open_ms': stats(reads), 'save_as_ms': stats(writes),
            'render_ms': stats(renders), 'first_image_since_launch_ms': stats(first_images),
            'max_process_peak_rss_bytes_macos': max(memory),
            'source_unchanged': True, 'failed_open_retains_draft': 'pass', 'saved_scene_cli_validation': 'pass',
            'scope': 'one new process per round; local synthetic fixture; sandbox denies network and child execution'}


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--binary', required=True)
    parser.add_argument('--fixture', required=True)
    parser.add_argument('--iterations', type=int, default=100)
    args = parser.parse_args()
    assert args.iterations > 0
    print(json.dumps(run(args.binary, args.fixture, args.iterations), indent=2))
