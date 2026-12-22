"""Build a single noninteractive launcher with inputs fixed by the trusted job."""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def render(run, packet_id, packet_sha):
    inputs = dict(RUN=run, PACKET_ID=packet_id,
                  PACKET_SHA=packet_sha)
    if not re.fullmatch('[1-9][0-9]{0,19}', run):
        raise ValueError('Invalid run ID')
    for key, size in [('PACKET_ID', 32), ('PACKET_SHA', 64)]:
        if not re.fullmatch('[0-9a-fA-F]{' + str(size) + '}', inputs[key]):
            raise ValueError('Invalid ' + key)
    body = (HERE / 'Run-Axiom-SDK.cmd.in').read_text()
    for key, value in inputs.items():
        body = body.replace('__' + key + '__', value)
    if re.search('__([A-Z_]+)__', body):
        raise ValueError('Unresolved placeholder')
    return body


if __name__ == '__main__':
    with open('Run.cmd', 'xb') as f:
        f.write(render(*sys.argv[1:]).replace('\n','\r\n').encode('ascii'))
