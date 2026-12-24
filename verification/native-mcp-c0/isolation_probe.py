#!/usr/bin/env python3
"""Check two real stdio processes, interruption and queued cancellation."""
import argparse
import copy
import json
import os
from pathlib import Path
import tempfile

from probe import Client, text


def begin(command, cwd, scene):
    client = Client(command, cwd)
    client.call('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {},
                               'clientInfo': {'name': 'c1-isolation', 'version': '1'}})
    client.send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})
    revision = text(client.tool('new_board'))['revision']
    changes = [{'action': 'add', 'after': obj} for obj in scene['objects']]
    revision = text(client.tool('patch_board', {'revision': revision, 'changes': changes}))['revision']
    return client, revision


def send_request(client, method, params):
    client.next_id += 1
    ident = client.next_id
    client.send({'jsonrpc': '2.0', 'id': ident, 'method': method, 'params': params})
    return ident


def run(args):
    scene = json.loads(Path(args.fixture).read_bytes())
    with tempfile.TemporaryDirectory(prefix='axiom-c1-isolation-') as tmp:
        a, rev_a = begin(args.command, tmp, scene)
        b, rev_b = begin(args.command, tmp, scene)
        a_killed = False
        try:
            assert rev_a != rev_b
            b.tool('patch_board', {'revision': rev_a, 'changes': []}, error=True)
            assert text(b.tool('query_draft')) == {'revision': rev_b, 'scene': scene}
            send_request(a, 'tools/call', {'name': 'render_draft', 'arguments': {'bounds': [0, 0, 1300, 1300]}})
            a.p.kill()
            _, status, _ = os.wait4(a.p.pid, 0)
            a.p.returncode = os.waitstatus_to_exitcode(status)
            a_killed = True
            assert a.p.returncode < 0
            a.p.stdin.close(); a.p.stdout.close(); a.err.close()
            assert text(b.tool('query_draft')) == {'revision': rev_b, 'scene': scene}

            # The serial server cannot consume cancellation during a callback.
            # Queue a mutation behind render, time out locally without replay,
            # then drain both original responses and reconcile draft state.
            render_id = send_request(b, 'tools/call', {'name': 'render_draft',
                                                       'arguments': {'bounds': [0, 0, 1300, 1300]}})
            b.send({'jsonrpc': '2.0', 'method': 'notifications/cancelled',
                    'params': {'requestId': render_id, 'reason': 'test'}})
            before = scene['objects'][0]
            after = copy.deepcopy(before); after['transform'][4] += 1
            patch_id = send_request(b, 'tools/call', {'name': 'patch_board', 'arguments': {
                'revision': rev_b, 'changes': [{'action': 'update', 'before': before, 'after': after}]}})
            ping_id = send_request(b, 'ping', {})
            try:
                b.read(timeout=0)
                raise AssertionError('test did not create a client-side timeout')
            except TimeoutError:
                pass
            render_response, patch_response, ping_response = b.read(), b.read(), b.read()
            assert [render_response['id'], patch_response['id'], ping_response['id']] == [render_id, patch_id, ping_id]
            assert not render_response['result'].get('isError', False)
            assert not patch_response['result'].get('isError', False)
            patched = text(patch_response['result'])
            assert patched['revision'] != rev_b and patched['results'][0]['status'] == 'applied'
            expected = copy.deepcopy(scene); expected['objects'][0] = after
            assert text(b.tool('query_draft')) == {'revision': patched['revision'], 'scene': expected}
            assert not list(Path(tmp).glob('.axiom-mcp-*'))
        finally:
            if not a_killed:
                a.close()
            b.close()
        fresh = Client(args.command, tmp)
        try:
            fresh.call('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {},
                                      'clientInfo': {'name': 'c1-isolation-fresh', 'version': '1'}})
            fresh.send({'jsonrpc': '2.0', 'method': 'notifications/initialized'})
            fresh.tool('query_draft', error=True)
            fresh_revision = text(fresh.tool('new_board'))['revision']
            assert fresh_revision not in (rev_a, rev_b)
            fresh.tool('patch_board', {'revision': rev_b, 'changes': []}, error=True)
        finally:
            fresh.close()
    return {'independent_revisions': 'pass', 'killed_client_reaped': 'pass',
            'other_client_state_after_kill': 'pass', 'client_timeout_without_replay': 'pass',
            'queued_cancellation_and_serial_response_order': 'pass', 'reconciled_single_patch': 'pass',
            'fresh_process_has_no_draft_and_rejects_foreign_revision': 'pass', 'temporary_files_remaining': 0,
            'limits': 'kill is sent immediately after render request, so callback execution before kill is not established; client timeout is local'}


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--fixture', required=True)
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.command and args.command[0] == '--': args.command.pop(0)
    assert args.command
    print(json.dumps(run(args), indent=2))
