"""Source-profile no-replace project file operations in an authorized directory."""
import base64
import hashlib
import json
import os
import stat
import sys
import uuid

LIMIT = 32 * 1024 * 1024


def fail(code):
    raise ValueError(code)


def name_valid(name):
    return (isinstance(name, str) and name.endswith('.axiom') and name not in ('.', '..')
            and '/' not in name and '\\' not in name and '\0' not in name
            and len(name.encode('utf-8')) <= 255)


def main(request):
    if os.name == 'nt':
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from windows_store import project
        return project(request, name_valid, LIMIT)
    directory = request.get('directory')
    if not isinstance(directory, str) or not os.path.isabs(directory) or os.path.realpath(directory) != directory:
        fail('PROJECT_DIRECTORY_INVALID')
    root = os.open(directory, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    linked = False
    try:
        info = os.fstat(root)
        identity = {'dev': str(info.st_dev), 'ino': str(info.st_ino)}
        if request['op'] == 'identify':
            return identity
        if request.get('identity') != identity:
            fail('PROJECT_DIRECTORY_CHANGED')
        name = request.get('name')
        if not name_valid(name):
            fail('PROJECT_NAME_INVALID')
        if request['op'] == 'read':
            fd = os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=root)
            try:
                before = os.fstat(fd)
                if not stat.S_ISREG(before.st_mode) or before.st_size > LIMIT:
                    fail('PROJECT_FILE_INVALID')
                with os.fdopen(fd, 'rb', closefd=False) as stream:
                    data = stream.read(LIMIT + 1)
                after = os.fstat(fd)
                if len(data) > LIMIT or (before.st_dev, before.st_ino, before.st_size, before.st_mtime_ns, before.st_ctime_ns) != (after.st_dev, after.st_ino, after.st_size, after.st_mtime_ns, after.st_ctime_ns):
                    fail('PROJECT_FILE_CHANGED')
                return {'bytes': base64.b64encode(data).decode('ascii'), 'sha256': hashlib.sha256(data).hexdigest()}
            finally:
                os.close(fd)
        if request['op'] == 'create':
            data = base64.b64decode(request['bytes'], validate=True)
            if len(data) > LIMIT:
                fail('PROJECT_TOO_LARGE')
            temp = '.axiom-project-' + uuid.uuid4().hex
            fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=root)
            try:
                with os.fdopen(fd, 'wb', closefd=False) as stream:
                    stream.write(data)
                    stream.flush()
                    os.fsync(fd)
                try:
                    os.link(temp, name, src_dir_fd=root, dst_dir_fd=root, follow_symlinks=False)
                    linked = True
                except FileExistsError:
                    fail('PROJECT_FILE_EXISTS')
                try:
                    os.fsync(root)
                except OSError:
                    fail('PROJECT_PUBLISH_OUTCOME_UNKNOWN')
                return {'sha256': hashlib.sha256(data).hexdigest()}
            finally:
                try:
                    os.close(fd)
                except OSError:
                    if linked:
                        fail('PROJECT_PUBLISH_OUTCOME_UNKNOWN')
                    raise
                try:
                    os.unlink(temp, dir_fd=root)
                except FileNotFoundError:
                    pass
                except OSError:
                    if linked:
                        fail('PROJECT_PUBLISH_OUTCOME_UNKNOWN')
                    raise
        fail('PROJECT_OPERATION_INVALID')
    finally:
        try:
            os.close(root)
        except OSError:
            if linked:
                fail('PROJECT_PUBLISH_OUTCOME_UNKNOWN')
            raise


try:
    result = main(json.load(sys.stdin))
    print(json.dumps({'result': result}))
except Exception as error:
    code = str(error) if str(error).startswith('PROJECT_') else 'PROJECT_FILE_IO_FAILED'
    print(json.dumps({'error': code}))
    sys.exit(1)
