#!/usr/bin/env python3
"""Exercise an extracted CLI package with temporary credentials and loopback only."""
import base64
import json
import os
import secrets
import select
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

ORIGIN = 'http://127.0.0.1:54321'
LIVE_TOKEN = secrets.token_hex(32)
TOKENS = [secrets.token_hex(32), secrets.token_hex(32)]

def line(stream, timeout=12):
    fd = stream.fileno()
    deadline = time.monotonic() + timeout
    out = bytearray()
    while True:
        ready, _, _ = select.select([fd], [], [], max(0, deadline - time.monotonic()))
        if not ready:
            raise TimeoutError('waiting for JSON line')
        b = os.read(fd, 1)
        if not b:
            raise EOFError('transport closed')
        if b == b'\n':
            return json.loads(out)
        out += b
        if len(out) > 8 * 1024 * 1024:
            raise ValueError('oversized frame')

def send(stream, value):
    data = json.dumps(value, separators=(',', ':')).encode() + b'\n'
    stream.write(data)
    stream.flush()

def exact(sock, n):
    result = bytearray()
    while len(result) < n:
        part = sock.recv(n - len(result))
        if not part:
            raise EOFError('socket closed')
        result += part
    return bytes(result)

def send_frame(sock, value):
    body = json.dumps(value, separators=(',', ':')).encode()
    mask = secrets.token_bytes(4)
    size = len(body)
    header = bytes([0x81, 0x80 | size]) if size < 126 else bytes([0x81, 0xfe]) + struct.pack('!H', size)
    sock.sendall(header + mask + bytes(c ^ mask[i % 4] for i, c in enumerate(body)))

def recv_frame(sock):
    first, second = exact(sock, 2)
    assert first == 0x81 and not second & 0x80
    size = second & 127
    if size == 126:
        size = struct.unpack('!H', exact(sock, 2))[0]
    if size == 127:
        size = struct.unpack('!Q', exact(sock, 8))[0]
    return json.loads(exact(sock, size))

class Agent:
    def __init__(self, port, hold_patch=False, session='session'):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=5)
        key = base64.b64encode(secrets.token_bytes(16)).decode()
        request = (f'GET / HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\n'
                   f'Connection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: {key}\r\nOrigin: {ORIGIN}\r\n\r\n')
        self.sock.sendall(request.encode())
        response = bytearray()
        while not response.endswith(b'\r\n\r\n'):
            response += exact(self.sock, 1)
        assert response.startswith(b'HTTP/1.1 101 '), response
        send_frame(self.sock, {'jsonrpc':'2.0','id':'register','method':'session.register','params':{
            'protocol':'axiom-live/1','token':LIVE_TOKEN,'sessionId':session,'canvasId':'board',
            'generation':secrets.token_hex(8),'capabilities':['scene.read','scene.patch']}})
        registered = recv_frame(self.sock)
        self.target = {'sessionId':session,'canvasId':'board','connectionId':registered['result']['connectionId']}
        self.sock.settimeout(None)
        self.patches = 0
        self.hold_patch = hold_patch
        self.entered = threading.Event()
        self.release = threading.Event()
        self.error = None
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        try:
            while True:
                request = recv_frame(self.sock)
                assert request['params']['target'] == self.target
                if request['method'] == 'scene.read':
                    result = {'basis':{'revision':str(self.patches)},'scene':{'objects':[]}}
                elif request['method'] == 'scene.patch':
                    self.patches += 1
                    if self.hold_patch:
                        self.entered.set()
                        self.release.wait(10)
                    result = {'status':'applied'}
                else:
                    raise AssertionError(request)
                send_frame(self.sock, {'jsonrpc':'2.0','id':request['id'],'result':result})
        except (EOFError, OSError):
            pass
        except Exception as exc:
            self.error = exc

    def close(self):
        self.release.set()
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.sock.close()
        self.thread.join(timeout=5)
        assert not self.thread.is_alive()
        if self.error:
            raise self.error

class Client:
    def __init__(self, binary, directory, token):
        self.process = subprocess.Popen([binary,'mcp','--shared-proxy','--shared-directory',directory],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0,
            env=dict(os.environ, AXIOM_SHARED_TOKEN=token))
        self.next_id = 0
        self.rpc('initialize', {'protocolVersion':'2025-06-18','capabilities':{},'clientInfo':{'name':'shared-test','version':'1'}})
        send(self.process.stdin, {'jsonrpc':'2.0','method':'notifications/initialized'})

    def start(self, name, arguments):
        self.next_id += 1
        send(self.process.stdin, {'jsonrpc':'2.0','id':self.next_id,'method':'tools/call','params':{'name':name,'arguments':arguments}})
        return self.next_id

    def finish(self, request_id):
        result = line(self.process.stdout)
        assert result['id'] == request_id, result
        return result['result']

    def rpc(self, method, params):
        self.next_id += 1
        send(self.process.stdin, {'jsonrpc':'2.0','id':self.next_id,'method':method,'params':params})
        result = line(self.process.stdout)
        assert result['id'] == self.next_id and 'result' in result, result
        return result['result']

    def call(self, name, arguments=None):
        return self.finish(self.start(name, arguments or {}))

    def close(self):
        if self.process.stdin and not self.process.stdin.closed:
            self.process.stdin.close()
        try:
            self.process.wait(timeout=6)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            raise
        assert self.process.returncode == 0, self.process.stderr.read().decode()

def value(result):
    assert not result.get('isError'), result
    return json.loads(result['content'][0]['text'])

def denied(result, code):
    assert result.get('isError') and code in result['content'][0]['text'], result

def stopped(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    return False

def main(binary):
    assert os.path.isabs(binary) and os.access(binary, os.X_OK)
    with tempfile.TemporaryDirectory(prefix='axiom-shared-product-') as temporary:
        directory = os.path.realpath(temporary)
        grants = [{'token':token,'targets':[{'sessionId':'session','canvasId':'board','read':True,'write':True,'revoke':False}]} for token in TOKENS]
        env = dict(os.environ, AXIOM_LIVE_TOKEN=LIVE_TOKEN, AXIOM_SHARED_GRANTS=json.dumps(grants))
        command = [binary,'mcp','--shared-supervisor','--shared-directory',directory,'--live-port','0','--live-origin',ORIGIN]
        supervisor = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0, env=env)
        clients, agents, child_pids = [], [], []
        rival = None
        try:
            ready = line(supervisor.stdout)
            assert ready['type'] == 'ready' and ready['restarted'] is False, ready
            first = ready['pid']; child_pids.append(first)
            first_command = subprocess.check_output(['ps','-p',str(first),'-o','command='], text=True).strip()
            assert first_command.startswith(binary + ' ') and LIVE_TOKEN not in first_command and all(t not in first_command for t in TOKENS)
            rival = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0, env=env)
            assert line(rival.stdout)['type'] == 'restarting'
            send(rival.stdin, {'type':'shutdown'})
            assert line(rival.stdout)['type'] == 'stopped'
            rival.wait(timeout=8)
            assert rival.returncode == 0
            rival = None
            primary = Agent(ready['port'], hold_patch=True); agents.append(primary)
            foreign = Agent(ready['port'], session='foreign'); agents.append(foreign)
            a, b = (Client(binary,directory,token) for token in TOKENS); clients.extend([a,b])
            assert value(a.call('live_targets')) == [primary.target]
            denied(a.call('live_read', {'target':foreign.target}), 'LIVE_TARGET_UNAVAILABLE')
            first_read = value(a.call('live_read', {'target':primary.target}))
            value(b.call('live_read', {'target':primary.target}))
            pending = a.start('live_patch', {'target':primary.target,'basis':first_read['basis'],'changes':[]})
            assert primary.entered.wait(5)
            os.kill(first, signal.SIGKILL)
            denied(a.finish(pending), 'LIVE_WRITE_OUTCOME_UNKNOWN')
            event = line(supervisor.stdout)
            assert event['type'] == 'restarting' and event['attempt'] == 1, event
            ready = line(supervisor.stdout)
            assert ready['type'] == 'ready' and ready['restarted'] is True, ready
            second = ready['pid']; child_pids.append(second)
            assert first != second and stopped(first)
            second_command = subprocess.check_output(['ps','-p',str(second),'-o','command='], text=True).strip()
            assert second_command.startswith(binary + ' ') and LIVE_TOKEN not in second_command and all(t not in second_command for t in TOKENS)
            primary.close(); agents.remove(primary)
            foreign.close(); agents.remove(foreign)
            replacement = Agent(ready['port']); agents.append(replacement)
            # Reinitialization is the only replay permitted; allow both proxies to reconnect.
            time.sleep(1.3)
            assert value(a.call('live_targets')) == []
            assert replacement.patches == 0
            send(supervisor.stdin, {'type':'authorize','requestId':'restore','sessionId':'session','canvasId':'board'})
            authorization = line(supervisor.stdout)
            assert authorization['type'] == 'authorized' and authorization['requestId'] == 'restore', authorization
            denied(a.call('live_read', {'target':primary.target}), 'LIVE_TARGET_UNAVAILABLE')
            denied(b.call('live_patch', {'target':replacement.target,'basis':first_read['basis'],'changes':[]}), 'LIVE_TARGET_UNAVAILABLE')
            current = value(a.call('live_read', {'target':replacement.target}))
            denied(b.call('live_patch', {'target':replacement.target,'basis':current['basis'],'changes':[]}), 'LIVE_TARGET_UNAVAILABLE')
            assert value(a.call('live_patch', {'target':replacement.target,'basis':current['basis'],'changes':[]}))['status'] == 'applied'
            current = value(b.call('live_read', {'target':replacement.target}))
            assert value(b.call('live_patch', {'target':replacement.target,'basis':current['basis'],'changes':[]}))['status'] == 'applied'
            assert replacement.patches == 2
            for client in clients: client.close()
            clients.clear()
            replacement.close(); agents.remove(replacement)
            send(supervisor.stdin, {'type':'shutdown'})
            assert line(supervisor.stdout)['type'] == 'stopped'
            supervisor.wait(timeout=8)
            assert supervisor.returncode == 0 and all(stopped(pid) for pid in child_pids)
            # Killing the supervisor itself must also close the owner's
            # control channel and leave no detached owner or socket.
            supervisor = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0, env=env)
            final_ready = line(supervisor.stdout)
            assert final_ready['type'] == 'ready'
            third = final_ready['pid']; child_pids.append(third)
            supervisor.kill(); supervisor.wait(timeout=8)
            deadline = time.monotonic() + 6
            while not stopped(third) and time.monotonic() < deadline:
                time.sleep(.05)
            assert stopped(third) and not os.path.exists(os.path.join(directory,'broker.sock'))
            print('shared takeover passed; owner PIDs:', first, second, third)
        finally:
            if rival and rival.poll() is None:
                rival.terminate()
                try: rival.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    rival.kill(); rival.wait()
            for agent in agents:
                try: agent.close()
                except Exception: pass
            for client in clients:
                if client.process.poll() is None:
                    client.process.kill()
                client.process.wait()
            if supervisor.poll() is None:
                supervisor.terminate()
                try: supervisor.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    supervisor.kill(); supervisor.wait()
            for pid in child_pids:
                if not stopped(pid):
                    os.kill(pid, signal.SIGKILL)

if __name__ == '__main__':
    main(os.path.realpath(sys.argv[1]))
