"""Windows x64 private Scene IO. Match the CLI's windows_io and draft/Files contract."""
from contextlib import contextmanager, ExitStack
import ctypes as c
from ctypes import wintypes as w
import re
import sys
import uuid

if sys.version_info < (3, 12) or c.sizeof(c.c_void_p) != 8 or sys.implementation.name != 'cpython':
    raise RuntimeError('unsupported Windows interpreter')

kernel = c.WinDLL('kernel32', use_last_error=True)
nt = c.WinDLL('ntdll')
P, H, D = c.c_void_p, w.HANDLE, w.DWORD
READ_ATTRIBUTES, TRAVERSE, SYNCHRONIZE = 0x80, 0x20, 0x100000
READ_DATA, GENERIC_WRITE, DELETE = 1, 0x40000000, 0x10000
SHARE_ALL, FILE_OPEN, FILE_CREATE = 7, 1, 2
OPEN_REPARSE_POINT, SYNCHRONOUS = 0x00200000, 0x20
ATTR_DIRECTORY, ATTR_REPARSE = 0x10, 0x400
FILE_BASIC_INFO, FILE_STANDARD_INFO, FILE_ID_INFO = 0, 1, 18
FILE_DISPOSITION_INFO, NT_FILE_RENAME_INFORMATION = 4, 10


class Name(c.Structure):
    _fields_ = [('length', w.USHORT), ('capacity', w.USHORT), ('buffer', w.LPWSTR)]


class Attributes(c.Structure):
    _fields_ = [('size', D), ('root', H), ('name', c.POINTER(Name)),
                ('flags', D), ('security', P), ('quality', P)]


class Basic(c.Structure):
    _fields_ = [('created', c.c_int64), ('access', c.c_int64), ('write', c.c_int64),
                ('change', c.c_int64), ('attributes', D)]


class Standard(c.Structure):
    _fields_ = [('allocation', c.c_int64), ('size', c.c_int64), ('links', D),
                ('pending', c.c_ubyte), ('directory', c.c_ubyte)]


def bind(function, result, *args):
    function.restype = result
    function.argtypes = args
    return function


create = bind(kernel.CreateFileW, H, w.LPCWSTR, D, D, P, D, D, H)
close = bind(kernel.CloseHandle, w.BOOL, H)
file_type = bind(kernel.GetFileType, D, H)
get_info = bind(kernel.GetFileInformationByHandleEx, w.BOOL, H, D, P, D)
final_path = bind(kernel.GetFinalPathNameByHandleW, D, H, w.LPWSTR, D, D)
read = bind(kernel.ReadFile, w.BOOL, H, P, D, c.POINTER(D), P)
write = bind(kernel.WriteFile, w.BOOL, H, P, D, c.POINTER(D), P)
flush = bind(kernel.FlushFileBuffers, w.BOOL, H)
set_info = bind(kernel.SetFileInformationByHandle, w.BOOL, H, D, P, D)
nt_create = bind(nt.NtCreateFile, w.LONG, c.POINTER(H), D, P, P, P, D, D, D, D, P, D)
nt_set = bind(nt.NtSetInformationFile, w.LONG, H, P, P, D, D)
dos_error = bind(nt.RtlNtStatusToDosError, D, w.LONG)


def check(ok):
    if not ok:
        raise c.WinError(c.get_last_error())


@contextmanager
def owned(handle):
    check(handle and handle != H(-1).value)
    try:
        yield handle
    finally:
        check(close(handle))


def relative(root, name, access, disposition=FILE_OPEN, *, share=SHARE_ALL):
    # One counted UTF-16 component, never a path or stream. Do not traverse a reparse point.
    length = len(name.encode('utf-16-le'))
    if not 0 < length <= 510 or name.endswith((' ', '.')) or re.search(r'[\\/:*\x00?"<>|]', name):
        raise ValueError('INVALID_FILE')
    string = Name(length, length, name)
    attrs = Attributes(c.sizeof(Attributes), root, c.pointer(string), 0x40, None, None)  # OBJ_CASE_INSENSITIVE
    handle = H()
    status = nt_create(c.byref(handle), access | SYNCHRONIZE, c.byref(attrs), (P * 2)(), None,
                       0x80, share if disposition == FILE_OPEN else 0, disposition,
                       OPEN_REPARSE_POINT | SYNCHRONOUS, None, 0)
    if status < 0:
        raise c.WinError(dos_error(status))
    return owned(handle.value)


def info(handle, kind, record):
    check(get_info(handle, kind, c.byref(record), c.sizeof(record)))
    return record


def identity(handle):
    # FILE_ID_INFO = 64-bit volume serial + all 128 file ID bits, transported as opaque hex.
    raw = bytes(info(handle, FILE_ID_INFO, (c.c_ubyte * 24)()))
    return {'dev': raw[:8].hex(), 'ino': raw[8:].hex()}


def regular(handle, directory):
    basic = info(handle, FILE_BASIC_INFO, Basic())
    if (file_type(handle) != 1 or basic.attributes & ATTR_REPARSE
            or bool(basic.attributes & ATTR_DIRECTORY) != directory):
        raise ValueError('INVALID_FILE')
    return basic


@contextmanager
def directory(request, *, leaf_access=0, share=SHARE_ALL):
    path = request['directory'].replace('/', '\\')
    if not re.fullmatch(r'[A-Za-z]:\\[^\x00]*', path):
        raise ValueError('AUTHORIZED_DIRECTORY_CHANGED')
    path = path[:3] + path[3:].rstrip('\\')
    with ExitStack() as handles:
        try:
            root = handles.enter_context(owned(create(path[:3], READ_ATTRIBUTES | TRAVERSE, SHARE_ALL,
                                                     None, 3, 0x02000000 | OPEN_REPARSE_POINT, None)))
            regular(root, True)
            parts = path[3:].split('\\') if path[3:] else ()
            for i, part in enumerate(parts):
                access = READ_ATTRIBUTES | TRAVERSE | (leaf_access if i == len(parts)-1 else 0)
                root = handles.enter_context(relative(root, part, access, share=share))
                regular(root, True)
            canonical = c.create_unicode_buffer(32768)
            count = final_path(root, canonical, len(canonical), 0)
            if not 0 < count < len(canonical) or canonical.value.lower() != ('\\\\?\\' + path).lower():
                raise ValueError('noncanonical grant')
            stamp = identity(root)
            if request['op'] != 'identify' and any(request[k] != v for k, v in stamp.items()):
                raise ValueError('directory replaced')
        except (OSError, ValueError):
            raise ValueError('AUTHORIZED_DIRECTORY_CHANGED') from None
        yield root, stamp


def state(handle):
    basic = regular(handle, False)
    standard = info(handle, FILE_STANDARD_INFO, Standard())
    if standard.links != 1 or standard.pending:
        raise ValueError('INVALID_FILE')
    return standard.size, identity(handle), basic.write, basic.change


def read_file(root, name, limit):
    with relative(root, name, READ_DATA | READ_ATTRIBUTES) as handle:
        before = state(handle)
        if not 0 <= before[0] <= limit:
            raise ValueError('FILE_TOO_LARGE')
        data = bytearray()
        chunk, count = c.create_string_buffer(65536), D()
        while True:
            check(read(handle, chunk, len(chunk), c.byref(count), None))
            if not count.value:
                break
            if len(data) + count.value > limit:
                raise ValueError('FILE_TOO_LARGE')
            data.extend(chunk.raw[:count.value])
        with relative(root, name, READ_ATTRIBUTES) as current:
            if len(data) != before[0] or state(handle) != before or state(current) != before:
                raise ValueError('FILE_READ_ERROR')
        return data


def publish(handle, root, name):
    class Rename(c.Structure):
        _fields_ = [('replace', w.BOOLEAN), ('root', H), ('length', D), ('name', c.c_wchar * len(name))]
    # The grant restricts the final component to ASCII. Never replace an existing name.
    rename = Rename(False, root, len(name) * 2, name)
    status = nt_set(handle, (P * 2)(), c.byref(rename), c.sizeof(rename), NT_FILE_RENAME_INFORMATION)
    if status < 0:
        code = dos_error(status)
        if code in (80, 183):
            raise FileExistsError()
        raise c.WinError(code)


def create_file(root, request, data, mark_published):
    temp = '.axiom-mcp-' + uuid.uuid4().hex
    with relative(root, temp, GENERIC_WRITE | DELETE, FILE_CREATE) as handle:
        published = False
        try:
            offset, count = 0, D()
            while offset < len(data):
                chunk = data[offset:offset + 65536]
                check(write(handle, chunk, len(chunk), c.byref(count), None))
                if not count.value:
                    raise ValueError('FILE_WRITE_ERROR')
                offset += count.value
            check(flush(handle))
            with directory(request) as (verified, _):
                publish(handle, verified, request['name'])
                published = True
                mark_published()
        except Exception:
            # This handle may already name the output. Never delete a published file.
            if not published:
                flag = w.BOOL(True)
                check(set_info(handle, FILE_DISPOSITION_INFO, c.byref(flag), c.sizeof(flag)))
            raise


def operation(request, limit, decode_scene, mark_published):
    for name in (request['name'], request.get('output', request['name'])):
        if (not re.fullmatch(r'[a-zA-Z0-9_-]+\.axiom\.json', name) or len(name) > 255
                or re.fullmatch(r'(?i:CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])', name.split('.')[0])):
            raise ValueError('INVALID_FILE')
    with directory(request) as (root, stamp):
        if request['op'] == 'identify':
            return stamp
        if request['op'] == 'read':
            data = read_file(root, request['name'], limit)
            with directory(request):
                return decode_scene(data)
        if request['op'] != 'create':
            raise ValueError('INVALID_OPERATION')
        data = request['text'].encode('utf-8')
        if len(data) > limit:
            raise ValueError('FILE_TOO_LARGE')

        create_file(root, request, data, mark_published)
        return {'status': 'saved'}
