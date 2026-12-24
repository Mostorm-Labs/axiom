#!/usr/bin/env python3
"""Malformed and oversized input followed by a valid request on the same server."""
import argparse
import json
from probe import Client


parser = argparse.ArgumentParser()
parser.add_argument('--cwd',required=True)
parser.add_argument('command',nargs=argparse.REMAINDER)
args = parser.parse_args()
if args.command and args.command[0] == '--': args.command.pop(0)
assert args.command
client = Client(args.command,args.cwd)
try:
    client.call('initialize',{'protocolVersion':'2025-03-26','capabilities':{},
        'clientInfo':{'name':'c0-framing-test','version':'1'}})
    client.send({'jsonrpc':'2.0','method':'notifications/initialized'})
    for line in (b'{broken\n', b'{"jsonrpc":"2.0","id":1,"id":2,"method":"ping"}\n',
                 b'{"jsonrpc":"2.0","id":3,"method":"ping","padding":"' + b'x'*(8*1024*1024) + b'"}\n'):
        client.p.stdin.write(line)
        error = client.read()
        assert 'error' in error, error
        assert 'tools' in client.call('tools/list')
    print(json.dumps({'malformed':'recovered','duplicateKeys':'recovered',
                      'over8MiB':'drained and recovered'}))
finally:
    client.close()
