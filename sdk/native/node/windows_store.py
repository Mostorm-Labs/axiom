"""Windows private W5 store. The owner process holds both handles until Session close."""
import base64
from contextlib import contextmanager, ExitStack
import ctypes as c
from ctypes import wintypes as w
import hashlib
from importlib.util import module_from_spec, spec_from_file_location
import json
from pathlib import Path
import re
import secrets
import sys

if sys.version_info < (3, 12, 10):
    raise RuntimeError('Windows W5 requires CPython 3.12.10 or later')

# The source profile and local package both pin this private helper. Never
# import from the caller's cwd, PATH, or a separately installed MCP package.
_io = Path(__file__).resolve().parents[3] / 'packages/axiom-mcp/src/windows_files.py'
_spec = spec_from_file_location('windows_files', _io)
io = module_from_spec(_spec)
_spec.loader.exec_module(io)

P, D, H = io.P, io.D, io.H
ref = c.byref
bind, check = io.bind, io.check
security = c.WinDLL('advapi32', use_last_error=True)
free = bind(io.kernel.LocalFree, P, P)
process = bind(io.kernel.GetCurrentProcess, H)
open_token = bind(security.OpenProcessToken, w.BOOL, H, D, P)
token_info = bind(security.GetTokenInformation, w.BOOL, H, D, P, D, P)
security_info = bind(security.GetSecurityInfo, D, H, D, D, P, P, P, P, P)
get_ace = bind(security.GetAce, w.BOOL, P, D, P)
sid_string = bind(security.ConvertSidToStringSidW, w.BOOL, P, P)
volume = bind(io.kernel.GetVolumeInformationByHandleW, w.BOOL, H, P, D, P, P, P, w.LPWSTR, D)
drive_type = bind(io.kernel.GetDriveTypeW, D, w.LPCWSTR)

READ_CONTROL = 0x20000
FILE_OPEN_IF = 3
STORE_LIMIT = 64 * 1024 * 1024


def sid(value):
    text = w.LPWSTR()
    check(sid_string(value, ref(text)))
    try:
        return text.value
    finally:
        free(text)


def current_user():
    handle = H()
    check(open_token(process(), 8, ref(handle)))  # TOKEN_QUERY
    with io.owned(handle.value):
        user = c.create_string_buffer(256)
        check(token_info(handle, 1, user, len(user), ref(D())))  # TokenUser
        return sid(P.from_buffer(user))


USER = current_user()
# CPython's private 0700 directory grants OWNER RIGHTS, SYSTEM and local
# Administrators. Fail closed on a foreign owner, null DACL or unfamiliar ACE.
TRUSTED = {USER, 'S-1-3-4', 'S-1-5-18', 'S-1-5-32-544'}


def private(handle):
    owner, acl, descriptor = P(), P(), P()
    result = security_info(handle, 1, 5, ref(owner), None, ref(acl), None, ref(descriptor))
    if result:
        raise c.WinError(result)
    try:
        if not owner.value or sid(owner) != USER or not acl.value:
            raise ValueError('PRIVATE_ACCESS_REQUIRED')
        # ACL.AceCount, ACCESS_ALLOWED_ACE.Header.AceType and .SidStart.
        for index in range(c.c_ushort.from_address(acl.value + 4).value):
            entry = P()
            check(get_ace(acl, index, ref(entry)))
            if c.c_ubyte.from_address(entry.value).value != 0 or sid(entry.value + 8) not in TRUSTED:
                raise ValueError('PRIVATE_ACCESS_REQUIRED')
    finally:
        free(descriptor)


@contextmanager
def anchor(path):
    if not isinstance(path, str) or not re.match(r'^[A-Za-z]:[\\/]', path) or drive_type(path[:2] + '\\') != 3:
        raise ValueError('PROJECT_DIRECTORY_INVALID')
    # Pin every component without FILE_SHARE_DELETE. Request write access
    # only on the leaf so its directory entries can be flushed by handle.
    with io.directory({'op': 'identify', 'directory': path}, leaf_access=READ_CONTROL | io.GENERIC_WRITE,
                      share=3) as (root, stamp):
        fs = c.create_unicode_buffer(32)
        check(volume(root, None, 0, None, None, None, fs, len(fs)))
        if fs.value != 'NTFS':
            raise ValueError('PROJECT_DIRECTORY_INVALID')
        private(root)
        yield root, stamp


def verify_path(root, path):
    with io.directory({'op': 'identify', 'directory': path}) as (_, stamp):
        if stamp != io.identity(root):
            raise ValueError('PROJECT_DIRECTORY_CHANGED')
    private(root)


def describe(handle, name):
    private(handle)
    value = c.create_unicode_buffer(32768)
    count = io.final_path(handle, value, len(value), 0)
    if not 0 < count < len(value) or value.value.rsplit('\\', 1)[-1] != name:
        raise ValueError('PROJECT_NAME_INVALID')
    return io.state(handle)


def read(root, name, limit):
    with io.relative(root, name, io.READ_ATTRIBUTES | READ_CONTROL | io.READ_DATA) as handle:
        before = describe(handle, name)
        data = bytes(io.read_file(root, name, limit))
        if describe(handle, name) != before:
            raise ValueError('PROJECT_FILE_CHANGED')
        return data, before


def digest(data):
    return hashlib.sha256(data).hexdigest()


def rename(handle, root, name, replace):
    # FILE_RENAME_INFORMATION uses a byte count, including surrogate pairs.
    raw = name.encode('utf-16-le')

    class Rename(c.Structure):
        _fields_ = [('replace', w.BOOLEAN), ('root', H), ('length', D), ('name', c.c_ubyte * len(raw))]

    request = Rename(replace, root, len(raw), (c.c_ubyte * len(raw)).from_buffer_copy(raw))
    status = io.nt_set(handle, (P * 2)(), ref(request), c.sizeof(request), io.NT_FILE_RENAME_INFORMATION)
    if status < 0:
        code = io.dos_error(status)
        if code in (80, 183):
            raise FileExistsError()
        raise c.WinError(code)


def publish(root, path, name, data, expected, unknown):
    temp = '.axiom-' + secrets.token_hex(16)
    published = False
    try:
        access = io.GENERIC_WRITE | io.READ_ATTRIBUTES | READ_CONTROL | io.DELETE
        with io.relative(root, temp, access, io.FILE_CREATE) as handle:
            try:
                describe(handle, temp)
                offset, count = 0, D()
                while offset < len(data):
                    block = data[offset:offset + 65536]
                    check(io.write(handle, block, len(block), ref(count), None))
                    if not count.value:
                        raise ValueError('WRITE_FAILED')
                    offset += count.value
                check(io.flush(handle))
                verify_path(root, path)
                if expected is not None:
                    # Only the two private, single-writer names may be replaced.
                    if name not in ('checkpoint.json', 'project.axiom'):
                        raise ValueError('INVALID_TARGET')
                    with io.relative(root, name, io.READ_ATTRIBUTES | READ_CONTROL) as current:
                        if describe(current, name) != expected:
                            raise ValueError('MANAGED_SOURCE_CHANGED')
                rename(handle, root, name, expected is not None)
                published = True
                check(io.flush(root))
                verify_path(root, path)
            finally:
                if not published:
                    flag = w.BOOL(True)
                    check(io.set_info(handle, io.FILE_DISPOSITION_INFO, ref(flag), c.sizeof(flag)))
    except Exception:
        if published:
            raise ValueError(unknown) from None
        raise


class Store:
    def __init__(self, path):
        self.path = path
        self.loaded = False
        with ExitStack() as handles:
            self.root, _ = handles.enter_context(anchor(path))
            try:
                # The shared primitive gives FILE_OPEN_IF zero sharing. A second
                # worker cannot acquire, unlink or replace this live lock file.
                lock = handles.enter_context(io.relative(self.root, '.owner.lock',
                    READ_CONTROL | io.READ_ATTRIBUTES | io.READ_DATA | io.GENERIC_WRITE, FILE_OPEN_IF))
            except OSError as error:
                if error.winerror == 32:
                    raise ValueError('OWNER_BUSY') from None
                raise
            describe(lock, '.owner.lock')
            self.handles = handles.pop_all()

    def close(self):
        self.handles.close()

    def read_store(self):
        verify_path(self.root, self.path)
        try:
            data, self.expected = read(self.root, 'checkpoint.json', STORE_LIMIT)
        except FileNotFoundError:
            self.expected = None
            value = None
        else:
            value = json.loads(data)
            if not isinstance(value, dict):
                raise ValueError('INVALID_STORE')
        self.loaded = True
        return value

    def write_store(self, value):
        data = json.dumps(value, separators=(',', ':')).encode()
        if not self.loaded or len(data) > STORE_LIMIT:
            raise ValueError('INVALID_STORE')
        self.loaded = False
        publish(self.root, self.path, 'checkpoint.json', data, self.expected, 'STORE_OUTCOME_UNKNOWN')
        try:
            with io.relative(self.root, 'checkpoint.json', io.READ_ATTRIBUTES | READ_CONTROL) as handle:
                self.expected = describe(handle, 'checkpoint.json')
        except Exception:
            raise ValueError('STORE_OUTCOME_UNKNOWN') from None
        self.loaded = True

    def read_managed(self, limit):
        verify_path(self.root, self.path)
        try:
            return read(self.root, 'project.axiom', limit)
        except FileNotFoundError:
            raise ValueError('MANAGED_FILE_MISSING') from None
        except (OSError, ValueError):
            raise ValueError('MANAGED_FILE_INVALID') from None

    def write_managed(self, data, expected, limit):
        before = None
        if expected is not None:
            current, before = self.read_managed(limit)
            if 'sha256:' + digest(current) != expected:
                raise ValueError('MANAGED_SOURCE_CHANGED')
        try:
            publish(self.root, self.path, 'project.axiom', data, before, 'MANAGED_OUTCOME_UNKNOWN')
        except FileExistsError:
            raise ValueError('MANAGED_ALREADY_EXISTS') from None
        return 'sha256:' + digest(data)


def project(request, valid, limit):
    op, path = request['op'], request.get('directory')
    published = False
    try:
        with anchor(path) as (root, stamp):
            if op == 'identify':
                return stamp
            if request.get('identity') != stamp:
                raise ValueError('PROJECT_DIRECTORY_CHANGED')
            name = request.get('name')
            if (not valid(name) or re.search(r'[:*?"<>|\x00-\x1f~]', name)
                    or re.fullmatch(r'(?i:CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|COM[0-9¹²³]|LPT[0-9¹²³])',
                                    name.split('.')[0].rstrip(' '))):
                raise ValueError('PROJECT_NAME_INVALID')
            if op == 'read':
                data, _ = read(root, name, limit)
                verify_path(root, path)
                return {'bytes': base64.b64encode(data).decode('ascii'), 'sha256': digest(data)}
            if op != 'create':
                raise ValueError('PROJECT_OPERATION_INVALID')
            data = base64.b64decode(request['bytes'], validate=True)
            if len(data) > limit:
                raise ValueError('PROJECT_TOO_LARGE')
            try:
                publish(root, path, name, data, None, 'PROJECT_PUBLISH_OUTCOME_UNKNOWN')
            except FileExistsError:
                raise ValueError('PROJECT_FILE_EXISTS') from None
            published = True
            return {'sha256': digest(data)}
    except Exception:
        if published:
            raise ValueError('PROJECT_PUBLISH_OUTCOME_UNKNOWN') from None
        raise
