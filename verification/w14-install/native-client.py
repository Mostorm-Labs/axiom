#!/usr/bin/env python3
"""Independent SDK C-ABI consumer; shell owns bounded AXMB and save-as only."""
import hashlib
import json
import os
from pathlib import Path
import secrets
import select
import stat
import struct
import subprocess
import sys
import time

LIMIT = 32 * 1024 * 1024
U16 = struct.Struct('>H')
U32 = struct.Struct('>I')
SHAPE = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def decode(data):
    if len(data) > LIMIT: raise ValueError('PROJECT_TOO_LARGE')
    pos = 0
    def take(n):
        nonlocal pos
        if n < 0 or pos + n > len(data): raise ValueError('PROJECT_INVALID')
        part = data[pos:pos+n]; pos += n; return part
    def integer(codec): return codec.unpack(take(codec.size))[0]
    if take(4) != b'AXMB' or integer(U32) != 1: raise ValueError('PROJECT_INVALID')
    size = integer(U32)
    if not 0 < size <= 1024*1024: raise ValueError('PROJECT_INVALID')
    m = json.loads(take(size))
    if m.get('format') != 'axiom-bundle-v1' or m.get('version') != '1.0.0': raise ValueError('PROJECT_INVALID')
    snapshot = take(integer(U32))
    if not snapshot: raise ValueError('PROJECT_INVALID')
    count = integer(U32)
    if count > 4096 or count != len(m['blobs']): raise ValueError('PROJECT_INVALID')
    expected = {x['hash']: x for x in m['blobs']}
    if len(expected) != count: raise ValueError('PROJECT_INVALID')
    blobs = {}
    for _ in range(count):
        key = take(integer(U16)).decode(); mime = take(integer(U16)).decode(); blob = take(integer(U32))
        meta = expected.pop(key, None)
        if not meta or len(blob) != meta['byteLength'] or mime != meta.get('mimeType', '') or key != 'sha256:' + digest(blob):
            raise ValueError('PROJECT_RESOURCE_CORRUPT')
        blobs[key] = blob
    if pos != len(data) or expected: raise ValueError('PROJECT_INVALID')
    return m, snapshot, blobs


def encode(m, snapshot, blobs):
    head = json.dumps(m, separators=(',', ':'), ensure_ascii=False).encode()
    chunks = [b'AXMB', U32.pack(1), U32.pack(len(head)), head, U32.pack(len(snapshot)), snapshot, U32.pack(len(m['blobs']))]
    for meta in m['blobs']:
        key = meta['hash'].encode(); mime = meta.get('mimeType', '').encode(); blob = blobs[meta['hash']]
        chunks.extend([U16.pack(len(key)), key, U16.pack(len(mime)), mime, U32.pack(len(blob)), blob])
    result = b''.join(chunks)
    decode(result)
    return result


def frontier(revision):
    n = int(revision)
    if not 0 < n <= 0xffffffffffffffff: raise ValueError('REVISION_INVALID')
    out = [8, 1, 16, 1, 24]
    while n > 127: out.append((n & 127) | 128); n >>= 7
    return out + [n]


class Runtime:
    def __init__(self, executable):
        self.child = subprocess.Popen([executable], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        os.set_blocking(self.child.stdin.fileno(), False); os.set_blocking(self.child.stdout.fileno(), False)
        self.opened = False

    def exchange(self, action, request=None, payload=b''):
        data = json.dumps(request, separators=(',', ':')).encode() if request is not None else b''
        frame = action.encode() + U32.pack(len(data)) + U32.pack(len(payload)) + data + payload
        deadline = time.monotonic() + 60
        def ready(read, write):
            remain = deadline - time.monotonic()
            if remain <= 0: raise TimeoutError('NATIVE_OUTCOME_UNKNOWN')
            r, w, _ = select.select(read, write, [], remain)
            if not r and not w: raise TimeoutError('NATIVE_OUTCOME_UNKNOWN')
        view = memoryview(frame)
        while view:
            ready([], [self.child.stdin]); n = os.write(self.child.stdin.fileno(), view); view = view[n:]
        def read(n):
            out = bytearray()
            while len(out) < n:
                ready([self.child.stdout], []); part = os.read(self.child.stdout.fileno(), n - len(out))
                if not part: raise RuntimeError('NATIVE_OUTCOME_UNKNOWN')
                out.extend(part)
            return bytes(out)
        status = U32.unpack(read(4))[0]
        def field():
            size = U32.unpack(read(4))[0]
            if size > 128*1024*1024: raise ValueError('NATIVE_RESPONSE_TOO_LARGE')
            return read(size)
        reply, output = field(), field()
        if status: raise RuntimeError('NATIVE_TRANSPORT_FAILURE:' + str(status))
        return (json.loads(reply) if reply else None), output

    def call(self, request, payload=b''):
        result, output = self.exchange('C', request, payload)
        token = result.get('pendingToken')
        if token:
            deadline = time.monotonic() + 10
            while True:
                self.exchange('P')
                receipt, _ = self.exchange('C', {'command':'pendingReceipt', **token})
                if receipt.get('done'):
                    result = {**result, **receipt}; result.pop('pendingToken', None); break
                if time.monotonic() >= deadline: raise TimeoutError('NATIVE_OUTCOME_UNKNOWN')
                time.sleep(.005)
        if not result.get('ok'): raise RuntimeError('NATIVE_REJECTED:' + str(result.get('code')))
        return result, output

    def close(self):
        if self.opened:
            self.exchange('Q'); self.opened = False
        self.child.stdin.close(); self.child.wait(timeout=5)
        if self.child.returncode: raise RuntimeError('NATIVE_PROCESS_FAILED')

    def abort(self):
        if self.child.poll() is None:
            self.child.kill(); self.child.wait(timeout=5)


def publish(root, name, data):
    if not name or '/' in name or name in ('.','..'): raise ValueError('INVALID_NAME')
    temp = '.w14-' + secrets.token_hex(16); linked = False
    fd = os.open(temp, os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW, 0o600, dir_fd=root)
    try:
        with os.fdopen(fd, 'wb', closefd=False) as f: f.write(data); f.flush(); os.fsync(fd)
        os.link(temp, name, src_dir_fd=root, dst_dir_fd=root, follow_symlinks=False); linked = True
        os.fsync(root)
    except OSError as e:
        if linked: raise RuntimeError('PUBLISH_OUTCOME_UNKNOWN') from e
        raise
    finally:
        os.close(fd); os.unlink(temp, dir_fd=root)


def main():
    if len(sys.argv) != 5: raise ValueError('usage: native-client.py DRIVER PROJECT_DIRECTORY INPUT_SHA OUTPUT_PREFIX')
    driver, directory, expected, prefix = sys.argv[1:]
    if not os.path.isabs(driver) or not os.path.isabs(directory) or os.path.realpath(directory) != directory:
        raise ValueError('ABSOLUTE_PATH_REQUIRED')
    if prefix != 'independent': raise ValueError('INVALID_PREFIX')
    root = os.open(directory, os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    runtime = Runtime(driver)
    try:
        st = os.fstat(root)
        if st.st_uid != os.getuid() or st.st_mode & 0o077: raise ValueError('INVALID_PRIVATE_DIRECTORY')
        def read_input():
            fd = os.open('new.axiom', os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK, dir_fd=root)
            try:
                before = os.fstat(fd)
                if not stat.S_ISREG(before.st_mode) or before.st_size > LIMIT: raise ValueError('INVALID_SOURCE')
                with os.fdopen(fd, 'rb', closefd=False) as f: data = f.read(LIMIT+1)
                after = os.fstat(fd)
                if (before.st_dev,before.st_ino,before.st_size,before.st_mtime_ns,before.st_ctime_ns) != (after.st_dev,after.st_ino,after.st_size,after.st_mtime_ns,after.st_ctime_ns): raise ValueError('SOURCE_CHANGED')
                return data
            finally: os.close(fd)
        source = read_input()
        if digest(source) != expected: raise ValueError('SOURCE_HASH_MISMATCH')
        for name in ('independent.axiom','independent.png'):
            try: os.stat(name, dir_fd=root, follow_symlinks=False)
            except FileNotFoundError: continue
            raise ValueError('OUTPUT_EXISTS')
        manifest, snapshot, blobs = decode(source)
        m = manifest
        options = {'documentId':m['documentId'], 'permission':'localSingleUser', 'restore':{
            'documentRevision':m['documentRevision'], 'recoveryFrontier':m['recoveryFrontier'],
            'checkpointDigest':m['checkpointDigest'], 'resourceBinding':'1'}}
        runtime.exchange('O', options, snapshot); runtime.opened = True
        def call(cmd, **fields): return runtime.call({'command':cmd, **fields})
        info = call('version')[0]
        if info['sourceRevision'] != '099372fee96a421a025acc50fbe95712770a3edb' or info['dirty'] is not False: raise ValueError('SDK_IDENTITY_MISMATCH')
        def state(): return call('state')[0]['value']
        def catalog(): return call('resource', action='list')[0]['value']
        def read_resource(token): return runtime.call({'command':'resource','action':'bytes','token':token})[1]
        entries = catalog()['entries']
        if not entries or not blobs: raise ValueError('RESOURCE_FIXTURE_REQUIRED')
        for entry in entries:
            token = call('resource', action='token', objectId=entry['resourceId'])[0]['value']
            blob = blobs[entry['sha256']]
            try: current = read_resource(token)
            except RuntimeError: current = b''
            if digest(current) != entry['sha256'][7:]: runtime.call({'command':'resource','action':'publish','token':token}, blob)
            token = call('resource', action='token', objectId=entry['resourceId'])[0]['value']
            if read_resource(token) != blob: raise ValueError('RESOURCE_READBACK_MISMATCH')
        before = state(); before_index = call('queryObjects')[0]['value']; shape_before = call('readShape', objectId=SHAPE)[0]['value']
        before_png = call('exportImage', options={'format':'png'})[1]
        changed = call('transformObjects', objectIds=[SHAPE], matrix=[1,0,0,1,12,0], generation=before['generation'])[0]
        if not changed.get('changed'): raise ValueError('EDIT_NOT_APPLIED')
        after = state(); shape_after = call('readShape', objectId=SHAPE)[0]['value']; after_index = call('queryObjects')[0]['value']
        before_objects = {obj['objectId']:obj for obj in before_index['objects']}
        after_objects = {obj['objectId']:obj for obj in after_index['objects']}
        if len(before_objects) != len(before_index['objects']) or set(before_objects) != set(after_objects): raise ValueError('OBJECT_SET_CHANGED')
        if any(before_objects[key] != after_objects[key] for key in before_objects if key != SHAPE): raise ValueError('OTHER_OBJECT_CHANGED')
        expected_shape = dict(shape_before)
        expected_shape['generation'] = shape_after['generation']
        expected_shape['transform'] = list(shape_before['transform'])
        expected_shape['transform'][4] += 12
        if shape_after != expected_shape: raise ValueError('SHAPE_EDIT_MISMATCH')
        png = call('exportImage', options={'format':'png'})[1]
        if shape_before == shape_after or before_png == png or not png.startswith(b'\x89PNG\r\n\x1a\n'): raise ValueError('EDIT_READBACK_FAILED')
        revision = str(int(m['documentRevision']) + 1); recovery = frontier(revision); current_catalog = catalog()
        snap_result, snap = call('snapshot', generation=after['generation'], documentRevision=revision, recoveryFrontier=recovery)
        for entry in current_catalog['entries']:
            token = call('resource', action='token', objectId=entry['resourceId'])[0]['value']
            data = read_resource(token)
            if len(data) != int(entry['byteLength']) or 'sha256:'+digest(data) != entry['sha256']: raise ValueError('RESOURCE_MISMATCH')
            if entry['sha256'] not in blobs:
                blobs[entry['sha256']] = data; m['blobs'].append({'hash':entry['sha256'],'byteLength':len(data)})
        if state()['generation'] != after['generation'] or catalog() != current_catalog: raise ValueError('CHECKPOINT_CHANGED')
        m.update(documentRevision=revision, generation=after['generation'], recoveryFrontier=recovery,
                 checkpointDigest=snap_result['checkpointDigest'], exportedAt=int(time.time()*1000))
        result = encode(m, snap, blobs)
        runtime.close()
        if digest(read_input()) != expected: raise ValueError('SOURCE_CHANGED')
        publish(root, 'independent.png', png)
        publish(root, 'independent.axiom', result)
        try: publish(root, 'independent.axiom', result)
        except FileExistsError: pass
        else: raise ValueError('OVERWRITE_ACCEPTED')
        print(json.dumps({'scope':'independent native ABI client; not a product', 'build':info,
            'documentId':m['documentId'], 'revision':revision, 'before':before, 'after':after,
            'shapeBefore':shape_before, 'shapeAfter':shape_after, 'objectsBefore':before_index,
            'objectsAfter':after_index, 'resources':current_catalog, 'originalSha256':expected,
            'projectSha256':digest(result), 'pngSha256':digest(png), 'pngBeforeSha256':digest(before_png),
            'blobHashes':sorted(blobs), 'duplicateRejected':True}))
    finally:
        runtime.abort(); os.close(root)


if __name__ == '__main__': main()
