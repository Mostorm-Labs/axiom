"""File operations relative to a verified open directory; never replace a name."""
import json
import os
import stat
import sys
import uuid

LIMIT = 8 * 1024 * 1024
# Report only stable codes to the adapter; never leak paths or tracebacks.
request = json.load(sys.stdin)
published = False

def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('DUPLICATE_KEY')
        result[key] = value
    return result

def decode_scene(data):
    if len(data) > LIMIT:
        raise ValueError('FILE_TOO_LARGE')
    text = data.decode('utf-8')
    try:
        json.loads(text, object_pairs_hook=unique_object)
    except (ValueError, RecursionError) as error:
        if isinstance(error, ValueError) and str(error) == 'DUPLICATE_KEY':
            raise
        raise ValueError('INVALID_JSON') from error
    return {'text': text}

def mark_published():
    global published
    published = True

def posix_operation():
    try:
        root = os.open(request['directory'], os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    except OSError:
        raise ValueError('AUTHORIZED_DIRECTORY_CHANGED')
    try:
        info = os.fstat(root)
        if str(info.st_dev) != request['dev'] or str(info.st_ino) != request['ino']:
            raise ValueError('AUTHORIZED_DIRECTORY_CHANGED')
        name = request['name']
        if request['op'] == 'read':
            fd = os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=root)
            try:
                if not stat.S_ISREG(os.fstat(fd).st_mode):
                    raise ValueError('INVALID_FILE')
                with os.fdopen(fd, 'rb', closefd=False) as stream:
                    data = stream.read(LIMIT + 1)
                result = decode_scene(data)
            finally:
                os.close(fd)
        elif request['op'] == 'create':
            data = request['text'].encode('utf-8')
            if len(data) > LIMIT:
                raise ValueError('FILE_TOO_LARGE')
            temp = '.axiom-mcp-' + uuid.uuid4().hex
            fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=root)
            try:
                with os.fdopen(fd, 'wb', closefd=False) as stream:
                    stream.write(data)
                    stream.flush()
                    os.fsync(fd)
                os.link(temp, name, src_dir_fd=root, dst_dir_fd=root, follow_symlinks=False)
                mark_published()
                result = {'status': 'saved'}
            finally:
                os.close(fd)
                os.unlink(temp, dir_fd=root)
        else:
            raise ValueError('INVALID_OPERATION')
        return result
    finally:
        os.close(root)

try:
    if os.name == 'nt':
        # Isolated Python excludes the script directory. Load only the bundled adapter.
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from windows_files import operation
        result = operation(request, LIMIT, decode_scene, mark_published)
    else:
        result = posix_operation()
    print(json.dumps(result), flush=True)
except Exception as error:
    if published:
        code = 'FILE_WRITE_OUTCOME_UNKNOWN'
    elif isinstance(error, UnicodeDecodeError):
        code = 'INVALID_JSON'
    elif isinstance(error, FileExistsError) and request.get('op') == 'create':
        code = 'OUTPUT_EXISTS'
    elif isinstance(error, ValueError) and str(error) in {
        'AUTHORIZED_DIRECTORY_CHANGED', 'INVALID_FILE', 'FILE_TOO_LARGE', 'INVALID_OPERATION', 'INVALID_JSON', 'DUPLICATE_KEY'
    }:
        code = str(error)
    elif isinstance(error, OSError):
        code = 'FILE_READ_ERROR' if request.get('op') == 'read' else 'FILE_WRITE_ERROR'
    else:
        code = 'FILE_OPERATION_FAILED'
    print(code, file=sys.stderr)
    sys.exit(1)
