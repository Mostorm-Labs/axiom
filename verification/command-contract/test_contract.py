#!/usr/bin/env python3
"""Replay shared draft vectors against a real C1 MCP executable."""
import copy
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]

def live_registrations(source):
    """Extract literal registrations and literal tuples bound to a registration loop."""
    direct = re.findall(
        r"registerTool\('([^']+)',\{description:commandDescriptions\.([a-z_]+)", source)
    registrations = dict(direct)
    assert len(direct) == len(registrations), 'duplicate literal registration'
    methods = {}
    loop = re.compile(
        r"for\s*\(\s*const\s*\[\s*(\w+)\s*,\s*(\w+)\s*\]\s+of\s*"
        r"\[(?P<entries>(?:\s*\[\s*'[^']+'\s*,\s*'[^']+'\s*\]\s*,?)+)\]"
        r"\s+as\s+const\s*\)\s*server\.registerTool\(\1\s*,\s*"
        r"\{\s*description\s*:\s*commandDescriptions\[\1\]", re.S)
    for match in loop.finditer(source):
        for name, method in re.findall(r"\[\s*'([^']+)'\s*,\s*'([^']+)'\s*\]", match['entries']):
            assert name not in registrations, ('duplicate registration', name)
            registrations[name] = name
            methods[name] = method
    return registrations, methods


def verify_live_registrations(source, generated):
    registrations, loop_methods = live_registrations(source)
    expected = {t['name']: t for t in generated if t['domain'] == 'live'}
    assert registrations == {name: name for name in expected}, (
        'live registrations mismatch', sorted(set(expected) - set(registrations)),
        sorted(set(registrations) - set(expected)))
    for name, method in loop_methods.items():
        assert expected[name].get('method') == method, (name, method, expected[name].get('method'))


def expand(value, values):
    if isinstance(value, str) and value.startswith('$'):
        return values[value[1:]]
    if isinstance(value, list):
        return [expand(v, values) for v in value]
    if isinstance(value, dict):
        return {k: expand(v, values) for k, v in value.items()}
    return value


def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: test_contract.py <native-cli>')
    corpus = json.loads((ROOT / 'verification/command-contract/cases.json').read_text())
    contract = json.loads((ROOT / 'tools/command-contract/contract.json').read_text())
    assert corpus['contractVersion'] == contract['contractVersion']
    scene = json.loads((ROOT / 'tools/axiom-cli/examples/scene.json').read_text())
    obj = scene['objects'][0]
    conflict = copy.deepcopy(obj)
    conflict['width'] += 1
    values = {'object': obj, 'conflictingObject': conflict}
    proc = subprocess.Popen([sys.argv[1], 'mcp'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    next_id = 0

    def request(method, params):
        nonlocal next_id
        next_id += 1
        proc.stdin.write(json.dumps({'jsonrpc': '2.0', 'id': next_id, 'method': method, 'params': params}) + '\n')
        proc.stdin.flush()
        reply = json.loads(proc.stdout.readline())
        assert reply.get('id') == next_id and 'error' not in reply, reply
        return reply['result']

    try:
        request('initialize', {'protocolVersion': '2025-06-18', 'capabilities': {}, 'clientInfo': {'name':'w0', 'version':'1'}})
        proc.stdin.write(json.dumps({'jsonrpc':'2.0', 'method':'notifications/initialized'}) + '\n')
        proc.stdin.flush()
        observed = {t['name']: t for t in request('tools/list', {})['tools']}
        generated = json.loads((ROOT / 'tools/command-contract/generated/mcp-tools.json').read_text())
        schema = json.loads((ROOT / 'tools/command-contract/generated/request.schema.json').read_text())

        def resolve(obj):
            if isinstance(obj, list): return [resolve(x) for x in obj]
            if isinstance(obj, dict):
                if '$ref' in obj:
                    return resolve(schema['$defs'][obj['$ref'].split('/')[-1]])
                return {k: resolve(v) for k, v in obj.items() if k != 'description'}
            return obj

        for tool in (t for t in generated if t['domain'] == 'draft'):
            actual = observed[tool['name']]
            assert actual['description'] == tool['description'], tool['name']
            assert actual['inputSchema'] == resolve(tool['inputSchema']), (tool['name'], actual['inputSchema'], resolve(tool['inputSchema']))
        assert set(observed) == {t['name'] for t in generated if t['domain'] == 'draft'}
        live_source = (ROOT / 'packages/axiom-mcp/src/live-stdio.ts').read_text()
        verify_live_registrations(live_source, generated)
        # P1 extends W0 discovery; these two routes are not W0 commands.
        extensions = set(re.findall(r"registerTool\('([^']+)',\{description:'", live_source))
        assert extensions == {'live_sessions', 'live_select'}
        for t in generated:
            if t.get('method'):
                assert "'" + t['method'] + "'" in live_source, t['name']
        cli_source = (ROOT / 'tools/axiom-cli/main.cpp').read_text()
        project_source = (ROOT / 'tools/axiom-cli/project.mjs').read_text()
        for cli in contract['cli']:
            assert '"' + cli['action'] + '"' in cli_source, cli['action']
            for option in re.findall(r'--[a-z-]+', cli['syntax']):
                source = project_source if cli['action'] == 'project' else cli_source
                assert ('"' + option + '"' in source or "'" + option + "'" in source), option
        print('PASS C1 descriptors and W0 Live names/descriptions/methods with P1 discovery')
        for case in corpus['draft']:
            result = request('tools/call', {'name': case['tool'], 'arguments': expand(case['arguments'], values)})
            if case['expect'] != 'ok':
                assert result.get('isError') and case['expect'] == result['content'][0]['text'], (case, result)
            else:
                assert not result.get('isError'), (case, result)
                body = json.loads(result['content'][0]['text'])
                if 'capture' in case: values[case['capture']] = body[case['capture']]
                if 'statuses' in case: assert [x['status'] for x in body['results']] == case['statuses'], case['id']
                if 'objects' in case: assert len(body['scene']['objects']) == case['objects'], case['id']
            print('PASS', case['id'])
    finally:
        proc.stdin.close()
        assert proc.wait(timeout=10) == 0
        proc.stdout.close()


if __name__ == '__main__':
    main()
