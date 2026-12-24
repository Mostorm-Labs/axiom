#!/usr/bin/env python3
"""Isolated TCP/MCP integration with mock browser agents; no user data."""
import base64
import json
import os
import secrets
import socket
import struct
import subprocess
import sys
import threading
import time

TOKEN = secrets.token_hex(32)
ORIGIN = 'http://127.0.0.1:54321'

def exact(sock, n):
    data = b''
    while len(data) < n:
        part = sock.recv(n - len(data))
        if not part:
            raise EOFError()
        data += part
    return data

def send_frame(sock, obj):
    data = json.dumps(obj, separators=(',', ':')).encode()
    mask = secrets.token_bytes(4)
    size = len(data)
    header = bytes([0x81, 0x80 | size]) if size < 126 else bytes([0x81, 0x80 | 126]) + struct.pack('!H', size)
    sock.sendall(header + mask + bytes(x ^ mask[i % 4] for i, x in enumerate(data)))

def recv_frame(sock):
    a, b = exact(sock, 2)
    assert a == 0x81 and not b & 0x80
    n = b & 127
    if n == 126: n = struct.unpack('!H', exact(sock, 2))[0]
    if n == 127: n = struct.unpack('!Q', exact(sock, 8))[0]
    return json.loads(exact(sock, n))

def connect(port, origin=ORIGIN):
    s = socket.create_connection(('127.0.0.1', port), timeout=3)
    s.settimeout(3)
    key = base64.b64encode(secrets.token_bytes(16)).decode()
    s.sendall((f'GET / HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: {key}\r\nOrigin: {origin}\r\n\r\n').encode())
    reply = b''
    while not reply.endswith(b'\r\n\r\n'):
        part = s.recv(1)
        if not part: break
        reply += part
    return s, reply

class Agent:
    def __init__(self, port, session, token=TOKEN):
        self.sock, reply = connect(port)
        assert reply.startswith(b'HTTP/1.1 101 ')
        self.session = session
        self.writes = 0
        self.sock.settimeout(3)
        send_frame(self.sock, {'jsonrpc':'2.0','id':'register','method':'session.register','params':{'protocol':'axiom-live/1','token':token,'sessionId':session,'canvasId':'board','generation':secrets.token_hex(8),'sessionName':'same','canvasName':'same','capabilities':['scene.read','scene.patch']}})
        answer = recv_frame(self.sock)
        self.target = {'sessionId':session, 'canvasId':'board', 'connectionId':answer['result']['connectionId']}
        self.sock.settimeout(None)
        self.worker = threading.Thread(target=self.run, daemon=True)
        self.worker.start()
    def run(self):
        try:
            while True:
                request = recv_frame(self.sock)
                assert request['params']['target'] == self.target
                if request['method'] == 'scene.read': result = {'basis':{'revision':str(self.writes),'owner':self.session},'scene':{'objects':[]}}
                elif request['method'] == 'scene.patch':
                    self.writes += 1
                    result = {'status':'applied','owner':self.session}
                else: raise AssertionError('unexpected method')
                send_frame(self.sock, {'jsonrpc':'2.0','id':request['id'],'result':result})
        except (EOFError, OSError): pass
    def close(self):
        try: self.sock.shutdown(socket.SHUT_RDWR)
        except OSError: pass
        self.sock.close(); self.worker.join(timeout=3)

def test(binary, read_only=False):
    env = dict(os.environ, AXIOM_LIVE_TOKEN=TOKEN)
    process = subprocess.Popen([binary,'mcp','--live-port','0','--live-origin',ORIGIN] + (['--live-read-only'] if read_only else []),stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,bufsize=1,env=env)
    agents = []
    try:
        line = process.stderr.readline()
        assert line.startswith('Axiom Live RPC listening on 127.0.0.1:'), line
        port = int(line.rsplit(':',1)[1])
        wrong, response = connect(port, 'http://evil.invalid')
        assert not response; wrong.close()
        bad, response = connect(port)
        assert response.startswith(b'HTTP/1.1 101 ')
        send_frame(bad, {'jsonrpc':'2.0','id':'r','method':'session.register','params':{'protocol':'axiom-live/1','token':'x'*64,'sessionId':'bad','canvasId':'board','generation':'g','capabilities':['scene.read']}})
        assert bad.recv(1) == b''; bad.close()
        a=Agent(port,'one');b=Agent(port,'two');agents.extend([a,b])
        counter=0
        def rpc(method,params):
            nonlocal counter
            counter+=1
            process.stdin.write(json.dumps({'jsonrpc':'2.0','id':counter,'method':method,'params':params})+'\n');process.stdin.flush()
            response=json.loads(process.stdout.readline());assert response['id']==counter,response
            return response['result']
        rpc('initialize',{'protocolVersion':'2025-06-18','capabilities':{},'clientInfo':{'name':'test','version':'1'}})
        process.stdin.write('{"jsonrpc":"2.0","method":"notifications/initialized"}\n');process.stdin.flush()
        def call(name,args=None):return rpc('tools/call',{'name':name,'arguments':args or {}})
        def value(r): assert not r.get('isError'),r;return json.loads(r['content'][0]['text'])
        def err(r,code): assert r.get('isError') and code in r['content'][0]['text'],r
        for _ in range(100):
            sessions=value(call('live_sessions'))
            if len(sessions)==2:break
            time.sleep(.01)
        assert len(sessions)==2 and {s['canvases'][0]['canvasName'] for s in sessions}=={'same'}
        old=a.target; ra=value(call('live_read',{'target':old})); rb=value(call('live_read',{'target':b.target}))
        err(call('live_patch',{'target':old,'basis':rb['basis'],'changes':[]}), 'LIVE_ACCESS_DENIED' if read_only else 'LIVE_BASIS_MISMATCH_NOT_DISPATCHED')
        err(call('live_patch_atomic',{'target':old,'basis':ra['basis'],'changes':[]}), 'LIVE_CAPABILITY_UNSUPPORTED')
        if read_only:
            err(call('live_patch',{'target':old,'basis':ra['basis'],'changes':[]}), 'LIVE_ACCESS_DENIED')
            assert a.writes==0 and b.writes==0
        else:
            assert value(call('live_patch',{'target':old,'basis':ra['basis'],'changes':[]}))['owner']=='one'
            assert a.writes==1 and b.writes==0
            err(call('live_patch',{'target':old,'basis':ra['basis'],'changes':[]}), 'LIVE_READ_REQUIRED_NOT_DISPATCHED')
        a.close(); agents.remove(a); c=Agent(port,'one');agents.append(c)
        for _ in range(100):
            if c.target in value(call('live_targets')):break
            time.sleep(.01)
        err(call('live_read',{'target':old}), 'LIVE_TARGET_UNAVAILABLE')
        assert value(call('live_read',{'target':c.target}))['basis']['owner']=='one'
        assert value(call('live_revoke',{'target':c.target}))['revoked']
        err(call('live_read',{'target':c.target}), 'LIVE_TARGET_UNAVAILABLE')
        assert value(call('live_read',{'target':b.target}))['basis']['owner']=='two'
        assert TOKEN not in line
    finally:
        for agent in agents:agent.close()
        process.stdin.close();process.wait(timeout=5)
        assert process.returncode == 0, process.stderr.read()

if __name__ == '__main__':
    test(sys.argv[1]);test(sys.argv[1],True)
    print('isolated loopback MCP integration passed')
