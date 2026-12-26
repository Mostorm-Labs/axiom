"""Private, create-only HTTPS storage for a single run's verified package bytes."""
import hashlib
import http.client
import os
from pathlib import Path
import re
import shutil
import sys
from urllib.parse import urlsplit


def transfer(method, path, run, revision, kind, digest=None):
    endpoint = urlsplit(os.environ['AXIOM_STORE_URL'])
    token = os.environ['AXIOM_STORE_TOKEN']
    if (endpoint.scheme != 'https' or not endpoint.hostname or endpoint.username or endpoint.query
            or endpoint.fragment or not token or method not in ('GET', 'PUT')
            or not re.fullmatch('[1-9][0-9]*', run) or not re.fullmatch('[a-f0-9]{40}', revision)
            or kind not in ('delivery', 'preview', 'protocol')
            or not re.fullmatch(r'[a-zA-Z0-9][a-zA-Z0-9_.-]*\.(zip|tgz|json)|SHA256SUMS', path.name)
            or path.is_symlink()):
        raise ValueError('Invalid release store request')
    uri = f"{endpoint.path.rstrip('/')}/{run}/{revision}/{kind}/{path.name}"
    conn = http.client.HTTPSConnection(endpoint.hostname, endpoint.port, timeout=240)
    headers = {'Authorization': 'Bearer ' + token}
    try:
        if method == 'PUT':
            headers.update({'If-None-Match': '*', 'Content-Length': str(path.stat().st_size)})
            with path.open('rb') as src:
                conn.request('PUT', uri, src, headers)
            if conn.getresponse().status not in (200, 201, 204):
                raise RuntimeError('Store rejected immutable upload')
        else:
            if not digest or not re.fullmatch('[a-f0-9]{64}', digest):
                raise ValueError('Expected digest is missing')
            conn.request('GET', uri, headers=headers)
            response = conn.getresponse()
            if response.status != 200:
                raise RuntimeError('Store read failed')
            path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            with path.open('xb') as dest:
                shutil.copyfileobj(response, dest)
            with path.open('rb') as src:
                if hashlib.file_digest(src, 'sha256').hexdigest() != digest:
                    path.unlink()
                    raise ValueError('Delivery digest mismatch')
    finally:
        conn.close()


def current(method, path, kind, digest=None):
    transfer(method, path, os.environ['GITHUB_RUN_ID'], os.environ['GITHUB_SHA'], kind, digest)


if __name__ == '__main__':
    method, kind, name, *args = sys.argv[1:]
    path = Path(name)
    if method == 'PUT':
        current(method, path, kind)
    elif len(args) == 1:
        current(method, path, kind, args[0])
    else:
        transfer(method, path, args[1], args[2], kind, args[0])
