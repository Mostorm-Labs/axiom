"""Real SDK snapshot/resource roundtrip, using a disposable synthetic document."""
import ctypes
import json
import sys
from pathlib import Path

lib = ctypes.CDLL(str(Path(sys.argv[1]).resolve() / 'lib/axiom.framework/axiom'))
buf = ctypes.c_uint64
lib.axiom_native_initialize.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
lib.axiom_native_create_headless.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
lib.axiom_native_call_binary.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(buf), ctypes.POINTER(buf)]
lib.axiom_native_buffer_copy.argtypes = [buf, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
lib.axiom_native_buffer_release.argtypes = [buf]
lib.axiom_native_close.argtypes = [ctypes.c_char_p]

def copy(handle):
    if not handle.value:
        return b''
    size = ctypes.c_size_t()
    lib.axiom_native_buffer_copy(handle, None, 0, ctypes.byref(size))
    data = ctypes.create_string_buffer(size.value)
    assert lib.axiom_native_buffer_copy(handle, data, size.value, ctypes.byref(size)) == 0
    assert lib.axiom_native_buffer_release(handle) == 0
    return data.raw

def call(session, request, payload=b''):
    encoded = json.dumps(request, separators=(',', ':')).encode()
    result, data = buf(), buf()
    source = ctypes.create_string_buffer(payload) if payload else None
    assert lib.axiom_native_call_binary(session, encoded, len(encoded), source, len(payload), ctypes.byref(result), ctypes.byref(data)) == 0
    reply, output = json.loads(copy(result)), copy(data)
    assert reply['ok'], reply
    return reply, output

def create(options, snapshot=b''):
    encoded = json.dumps(options, separators=(',', ':')).encode()
    source = ctypes.create_string_buffer(snapshot) if snapshot else None
    session = ctypes.create_string_buffer(33)
    assert lib.axiom_native_create_headless(encoded, len(encoded), source, len(snapshot), 512, 512, session) == 0
    return session

png = bytes([137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130])
options = {'permission':'localSingleUser', 'documentId':'1234567890abcdef1234567890abcdef'}
assert lib.axiom_native_initialize(None, 0) == 0
original = create(options)
try:
    call(original, {'command':'image','action':'import','mime':'image/png'}, png)
    state = call(original, {'command':'state'})[0]['value']
    assert state['objects'] == 1
    catalog = call(original, {'command':'resource','action':'list'})[0]['value']
    assert len(catalog['entries']) == 1
    entry = catalog['entries'][0]
    assert call(original, {'command':'resource','action':'bytes','token':entry['token']})[1] == png
    metadata = {'generation':state['generation'], 'documentRevision':'1', 'recoveryFrontier':[8,1,16,1,24,1]}
    result, snapshot = call(original, {'command':'snapshot', **metadata})
    assert snapshot and result['checkpointDigest']
finally:
    assert lib.axiom_native_close(original) == 0

restore = {'documentRevision':'1', 'recoveryFrontier':metadata['recoveryFrontier'], 'checkpointDigest':result['checkpointDigest'], 'resourceBinding':'1'}
reopened = create({**options, 'restore':restore}, snapshot)
try:
    state2 = call(reopened, {'command':'state'})[0]['value']
    assert state2['objects'] == 1 and state2['documentId'] == options['documentId']
    restored = call(reopened, {'command':'resource','action':'list'})[0]['value']
    assert len(restored['entries']) == 1 and restored['entries'][0]['resourceId'] == entry['resourceId']
    token = restored['entries'][0]['token']
    assert token is not None
    call(reopened, {'command':'resource','action':'publish','token':token}, png)
    assert call(reopened, {'command':'resource','action':'bytes','token':token})[1] == png
finally:
    assert lib.axiom_native_close(reopened) == 0
print('headless snapshot and image resource roundtrip passed')
