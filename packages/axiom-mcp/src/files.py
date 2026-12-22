"""File operations relative to a verified open directory; never replace a name."""
import json
import os
import stat
import sys
import uuid

LIMIT = 8 * 1024 * 1024
request = json.load(sys.stdin)
root = os.open(request['directory'], os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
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
            if len(data) > LIMIT:
                raise ValueError('FILE_TOO_LARGE')
            result = {'text': data.decode('utf-8')}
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
            result = {'status': 'saved'}
        finally:
            os.close(fd)
            os.unlink(temp, dir_fd=root)
    else:
        raise ValueError('INVALID_OPERATION')
    print(json.dumps(result))
finally:
    os.close(root)
