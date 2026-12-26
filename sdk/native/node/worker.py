"""Private owner-thread transport for the opt-in local headless host."""
import base64
import ctypes
import hashlib
import json
import os
import secrets
import stat
import sys
import time

if os.name == 'nt':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from windows_store import Store
else:
    import fcntl

MAX_FRAME = 192 * 1024 * 1024
MAX_BYTES = 128 * 1024 * 1024
MAX_PROJECT = 32 * 1024 * 1024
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
directory_fd = None
lock_fd = None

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

def acquire(directory):
    global directory_fd, lock_fd
    if os.name == 'nt':
        directory_fd = Store(directory)
        return
    if not isinstance(directory, str) or not os.path.isabs(directory) or os.path.realpath(directory) != directory:
        raise ValueError('INVALID_DIRECTORY')
    opened_dir = os.open(directory, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    opened_lock = None
    try:
        info = os.fstat(opened_dir)
        if info.st_uid != os.getuid() or info.st_mode & 0o077: raise ValueError('INVALID_DIRECTORY')
        opened_lock = os.open('.owner.lock', os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600, dir_fd=opened_dir)
        info = os.fstat(opened_lock)
        if not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or info.st_nlink != 1 or info.st_mode & 0o077:
            raise ValueError('INVALID_LOCK')
        try: fcntl.flock(opened_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError: raise ValueError('OWNER_BUSY')
    except BaseException:
        if opened_lock is not None: os.close(opened_lock)
        os.close(opened_dir)
        raise
    directory_fd, lock_fd = opened_dir, opened_lock

def read_store():
    if os.name == 'nt':
        return directory_fd.read_store()
    try: fd = os.open('checkpoint.json', os.O_RDONLY | os.O_NOFOLLOW, dir_fd=directory_fd)
    except FileNotFoundError: return None
    try:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or info.st_nlink != 1 or info.st_mode & 0o077 or info.st_size > 64 * 1024 * 1024:
            raise ValueError('INVALID_STORE')
        with os.fdopen(fd, 'rb', closefd=False) as stream: data = stream.read(64 * 1024 * 1024 + 1)
        if len(data) > 64 * 1024 * 1024: raise ValueError('INVALID_STORE')
        return json.loads(data)
    finally: os.close(fd)

def write_store(value):
    if os.name == 'nt':
        return directory_fd.write_store(value)
    data = json.dumps(value, separators=(',', ':')).encode()
    if len(data) > 64 * 1024 * 1024: raise ValueError('INVALID_STORE')
    name = '.checkpoint-' + secrets.token_hex(16)
    fd = os.open(name, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600, dir_fd=directory_fd)
    try:
        with os.fdopen(fd, 'wb', closefd=False) as stream: stream.write(data); stream.flush(); os.fsync(fd)
        os.replace(name, 'checkpoint.json', src_dir_fd=directory_fd, dst_dir_fd=directory_fd)
        os.fsync(directory_fd)
    finally:
        os.close(fd)
        try: os.unlink(name, dir_fd=directory_fd)
        except FileNotFoundError: pass

def read_managed():
    if os.name == 'nt':
        return directory_fd.read_managed(MAX_PROJECT)
    try: fd = os.open('project.axiom', os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=directory_fd)
    except FileNotFoundError: raise ValueError('MANAGED_FILE_MISSING')
    except OSError: raise ValueError('MANAGED_FILE_INVALID')
    try:
        before = os.fstat(fd)
        if not stat.S_ISREG(before.st_mode) or before.st_uid != os.getuid() or before.st_nlink != 1 or before.st_mode & 0o077 or before.st_size > MAX_PROJECT:
            raise ValueError('MANAGED_FILE_INVALID')
        with os.fdopen(fd, 'rb', closefd=False) as stream: data = stream.read(MAX_PROJECT + 1)
        after = os.fstat(fd)
        if len(data) > MAX_PROJECT or (before.st_dev, before.st_ino, before.st_size, before.st_mtime_ns, before.st_ctime_ns) != (after.st_dev, after.st_ino, after.st_size, after.st_mtime_ns, after.st_ctime_ns):
            raise ValueError('MANAGED_SOURCE_CHANGED')
        return data, before
    finally: os.close(fd)

def write_managed(data, expected):
    if not data or len(data) > MAX_PROJECT: raise ValueError('PROJECT_TOO_LARGE')
    if os.name == 'nt':
        return directory_fd.write_managed(data, expected, MAX_PROJECT)
    before = None
    if expected is not None:
        if not isinstance(expected, str) or len(expected) != 71 or not expected.startswith('sha256:') or any(c not in '0123456789abcdef' for c in expected[7:]):
            raise ValueError('MANAGED_SOURCE_CHANGED')
        current, before = read_managed()
        if 'sha256:' + hashlib.sha256(current).hexdigest() != expected: raise ValueError('MANAGED_SOURCE_CHANGED')
    name = '.project-' + secrets.token_hex(16)
    fd = os.open(name, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600, dir_fd=directory_fd)
    published = False
    try:
        with os.fdopen(fd, 'wb', closefd=False) as stream: stream.write(data); stream.flush(); os.fsync(fd)
        if before is None:
            try: os.link(name, 'project.axiom', src_dir_fd=directory_fd, dst_dir_fd=directory_fd, follow_symlinks=False)
            except FileExistsError: raise ValueError('MANAGED_ALREADY_EXISTS')
        else:
            try: current = os.stat('project.axiom', dir_fd=directory_fd, follow_symlinks=False)
            except FileNotFoundError: raise ValueError('MANAGED_SOURCE_CHANGED')
            if (before.st_dev, before.st_ino, before.st_size, before.st_mtime_ns, before.st_ctime_ns) != (current.st_dev, current.st_ino, current.st_size, current.st_mtime_ns, current.st_ctime_ns):
                raise ValueError('MANAGED_SOURCE_CHANGED')
            os.replace(name, 'project.axiom', src_dir_fd=directory_fd, dst_dir_fd=directory_fd)
        published = True
        try: os.fsync(directory_fd)
        except OSError: raise ValueError('MANAGED_OUTCOME_UNKNOWN')
        return 'sha256:' + hashlib.sha256(data).hexdigest()
    finally:
        try: os.close(fd)
        except OSError:
            if published: raise ValueError('MANAGED_OUTCOME_UNKNOWN')
            raise
        try: os.unlink(name, dir_fd=directory_fd)
        except FileNotFoundError: pass
        except OSError:
            if published: raise ValueError('MANAGED_OUTCOME_UNKNOWN')
            raise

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
            if action == 'lock' and directory_fd is None:
                acquire(message['directory'])
                result = {}
            elif action == 'store.read' and directory_fd is not None:
                result = {'state':read_store()}
            elif action == 'store.write' and directory_fd is not None:
                write_store(message['state']); result = {}
            elif action == 'managed.read' and directory_fd is not None:
                data, _ = read_managed(); result = {'bytes':base64.b64encode(data).decode()}
            elif action == 'managed.create' and directory_fd is not None:
                result = {'sha256':write_managed(unpack(message['bytes']), None)}
            elif action == 'managed.replace' and directory_fd is not None:
                if not isinstance(message.get('expected'), str): raise ValueError('MANAGED_SOURCE_CHANGED')
                result = {'sha256':write_managed(unpack(message['bytes']), message['expected'])}
            elif action == 'open' and session is None:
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
                        'error':str(error) if str(error) in ('NATIVE_OUTCOME_UNKNOWN', 'OPEN_REJECTED', 'CLOSE_REJECTED', 'OWNER_BUSY', 'STORE_OUTCOME_UNKNOWN', 'MANAGED_FILE_MISSING', 'MANAGED_FILE_INVALID', 'MANAGED_SOURCE_CHANGED', 'MANAGED_ALREADY_EXISTS', 'MANAGED_OUTCOME_UNKNOWN', 'PROJECT_TOO_LARGE') else 'HOST_REQUEST_FAILED'}
        sys.stdout.write(json.dumps(response, separators=(',', ':')) + '\n')
        sys.stdout.flush()
        if response.get('error') == 'NATIVE_OUTCOME_UNKNOWN':
            break
finally:
    if session is not None:
        lib.axiom_native_close(session)
    if lock_fd is not None: os.close(lock_fd)
    if directory_fd is not None:
        if os.name == 'nt': directory_fd.close()
        else: os.close(directory_fd)
