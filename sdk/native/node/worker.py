"""Private owner-thread transport for the opt-in local headless host."""
import base64
import ctypes
import json
import sys
import time

MAX_FRAME = 192 * 1024 * 1024
MAX_BYTES = 128 * 1024 * 1024
lib = ctypes.CDLL(sys.argv[1])
buf = ctypes.c_uint64
lib.axiom_native_initialize.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
lib.axiom_native_create_headless.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
lib.axiom_native_call_binary.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(buf), ctypes.POINTER(buf)]
lib.axiom_native_headless_pump.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
lib.axiom_native_buffer_copy.argtypes = [buf, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
lib.axiom_native_buffer_release.argtypes = [buf]
lib.axiom_native_close.argtypes = [ctypes.c_char_p]
session = None

def copy(handle):
    if not handle.value:
        return b''
    try:
        size = ctypes.c_size_t()
        lib.axiom_native_buffer_copy(handle, None, 0, ctypes.byref(size))
        if size.value > MAX_BYTES:
            raise ValueError('OUTPUT_TOO_LARGE')
        data = ctypes.create_string_buffer(size.value)
        if lib.axiom_native_buffer_copy(handle, data, size.value, ctypes.byref(size)) != 0:
            raise ValueError('BUFFER_COPY_FAILED')
        return data.raw
    finally:
        lib.axiom_native_buffer_release(handle)

def call(request, payload=b''):
    encoded = json.dumps(request, separators=(',', ':')).encode()
    source = ctypes.create_string_buffer(payload) if payload else None
    result, data = buf(), buf()
    status = lib.axiom_native_call_binary(session, encoded, len(encoded), source, len(payload), ctypes.byref(result), ctypes.byref(data))
    if status:
        if result.value: lib.axiom_native_buffer_release(result)
        if data.value: lib.axiom_native_buffer_release(data)
        raise RuntimeError('NATIVE_OUTCOME_UNKNOWN')
    try:
        reply = json.loads(copy(result))
    except BaseException:
        if data.value: lib.axiom_native_buffer_release(data)
        raise
    return reply, copy(data)

def unpack(value):
    if not isinstance(value, str) or len(value) > (MAX_BYTES + 2) // 3 * 4:
        raise ValueError('INVALID_BYTES')
    return base64.b64decode(value, validate=True)

if lib.axiom_native_initialize(None, 0) != 0:
    sys.exit(1)
try:
    while True:
        line = sys.stdin.buffer.readline(MAX_FRAME + 1)
        if not line:
            break
        if len(line) > MAX_FRAME or not line.endswith(b'\n'):
            break
        message = None
        try:
            message = json.loads(line)
            request_id = message['id']
            action = message['action']
            if action == 'open' and session is None:
                options = json.dumps(message['options'], separators=(',', ':')).encode()
                payload = unpack(message.get('bytes', ''))
                source = ctypes.create_string_buffer(payload) if payload else None
                candidate = ctypes.create_string_buffer(33)
                status = lib.axiom_native_create_headless(options, len(options), source, len(payload), 512, 512, candidate)
                if status: raise ValueError('OPEN_REJECTED')
                session = candidate
                result = {'owner': session.value.decode()}
            elif action == 'call' and session is not None:
                reply, output = call(message['request'], unpack(message.get('bytes', '')))
                pending = reply.get('pendingToken')
                if pending:
                    deadline = time.monotonic() + 10
                    while True:
                        if lib.axiom_native_headless_pump(session, 1): raise RuntimeError('NATIVE_OUTCOME_UNKNOWN')
                        terminal, _ = call({'command':'pendingReceipt', **pending})
                        if terminal.get('done'):
                            reply = {**reply, **terminal}; reply.pop('pendingToken', None)
                            break
                        if time.monotonic() >= deadline: raise RuntimeError('NATIVE_OUTCOME_UNKNOWN')
                        time.sleep(0.005)
                result = {'reply':reply, 'bytes':base64.b64encode(output).decode()}
            elif action == 'close' and session is not None:
                if lib.axiom_native_close(session): raise ValueError('CLOSE_REJECTED')
                session = None
                result = {}
            else:
                raise ValueError('INVALID_ACTION')
            response = {'id':request_id, 'result':result}
        except Exception as error:
            response = {'id':message.get('id') if isinstance(message, dict) else None,
                        'error':str(error) if str(error) in ('NATIVE_OUTCOME_UNKNOWN', 'OPEN_REJECTED', 'CLOSE_REJECTED') else 'HOST_REQUEST_FAILED'}
        sys.stdout.write(json.dumps(response, separators=(',', ':')) + '\n')
        sys.stdout.flush()
        if response.get('error') == 'NATIVE_OUTCOME_UNKNOWN':
            break
finally:
    if session is not None:
        lib.axiom_native_close(session)
