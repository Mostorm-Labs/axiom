#!/usr/bin/env python3
"""Probe the same AXMB bytes against the two Scene-draft MCP entry points."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'verification/native-mcp-c0'))
from probe import Client


def digest(data):
    return hashlib.sha256(data).hexdigest()


def run(binary, server, fixture):
    original = fixture.read_bytes()
    with tempfile.TemporaryDirectory(prefix='axiom-w10a-') as temporary:
        root = Path(temporary).resolve()
        report = {'fixture_sha256': digest(original), 'entries': {}}
        for name, prefix in [('native', [str(binary), 'mcp']), ('typescript', ['node', str(server)])]:
            directory = root / name
            directory.mkdir()
            source = directory / 'input.axiom.json'
            shutil.copyfile(fixture, source)
            output = directory / 'output.axiom.json'
            client = Client(prefix + ['--directory', str(directory), '--target', source.name,
                                      '--output', output.name], root)
            try:
                initialized = client.call('initialize', {'protocolVersion':'2025-06-18',
                    'capabilities':{}, 'clientInfo':{'name':'w10a-audit','version':'1'}})
                client.send({'jsonrpc':'2.0','method':'notifications/initialized'})
                tools = {x['name'] for x in client.call('tools/list')['tools']}
                rejected = client.tool('open_board', error=True)
                assert not output.exists() and digest(source.read_bytes()) == digest(original)
                report['entries'][name] = {'protocol':initialized['protocolVersion'],
                    'server':initialized['serverInfo'], 'render_draft': 'render_draft' in tools,
                    'open_rejected':bool(rejected.get('isError')),
                    'error':rejected.get('content'), 'output_created':output.exists(),
                    'source_sha256':digest(source.read_bytes())}
            finally:
                client.close()
        cli = subprocess.run([str(binary), 'scene', 'validate', str(fixture)], capture_output=True)
        assert cli.returncode != 0
        report['native_scene_validate_exit'] = cli.returncode
        assert report['entries']['native']['render_draft']
        assert not report['entries']['typescript']['render_draft']
        return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=lambda x:Path(x).resolve(strict=True), required=True)
    parser.add_argument('--server', type=lambda x:Path(x).resolve(strict=True), required=True)
    parser.add_argument('--fixture', type=lambda x:Path(x).resolve(strict=True), required=True)
    args = parser.parse_args()
    print(json.dumps(run(args.binary, args.server, args.fixture), indent=2))
