"""Build a single noninteractive launcher with inputs fixed by the trusted job."""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def render(run, workflow, packet_id, packet_sha, dll, adapter):
    inputs = dict(RUN=run, WORKFLOW=workflow, PACKET_ID=packet_id,
                  PACKET_SHA=packet_sha, DLL=dll, ADAPTER=adapter)
    if not re.fullmatch('[1-9][0-9]{0,19}', run):
        raise ValueError('Invalid run ID')
    for key, size in [('WORKFLOW', 40), ('PACKET_ID', 32), ('PACKET_SHA', 64),
                      ('DLL', 64), ('ADAPTER', 64)]:
        if not re.fullmatch('[0-9a-fA-F]{' + str(size) + '}', inputs[key]):
            raise ValueError('Invalid ' + key)
    cmd = (HERE / 'Run-Axiom-SDK.cmd.in').read_text()
    py = (HERE / 'gate.py').read_text() + '\n' + (HERE / 'worker.py').read_text().replace(
        '    from gate import check_tests,verify_receipt', '')
    marker = '# Axiom worker source'
    body = cmd + marker + '\n' + py
    for key, value in inputs.items():
        body = body.replace('__' + key + '__', value)
    if re.search('__([A-Z_]+)__', body) or body.rindex(marker) != len(body.split('\n'+marker+'\n')[0])+1:
        raise ValueError('Unresolved placeholder or ambiguous payload')
    compile(body[body.rindex(marker):], 'worker.py', 'exec')
    return body


if __name__ == '__main__':
    with open('Run.cmd', 'xb') as f:
        f.write(render(*sys.argv[1:]).replace('\n','\r\n').encode('ascii'))
