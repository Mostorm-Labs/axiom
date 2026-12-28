"""Bind the verified Web archive to the producing job, outside the artifact."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys


def receipt(archive, run, revision, attempt):
    with archive.open('rb') as source:
        digest = hashlib.file_digest(source, 'sha256').hexdigest()
    return f'{run}:{revision}:{attempt}:{digest}'


def verify(archive, expected, run, revision, current):
    # A downstream-only retry keeps the previous successful producer output.
    attempt = int(expected.split(':')[2]) if expected.count(':') == 3 else 0
    if not 1 <= attempt <= current or receipt(archive, run, revision, attempt) != expected:
        raise ValueError('Missing or mismatched Web SDK producer receipt')


if __name__ == '__main__':
    mode, path = sys.argv[1:]
    context = (os.environ['GITHUB_RUN_ID'], os.environ['GITHUB_SHA'], int(os.environ['GITHUB_RUN_ATTEMPT']))
    if mode == 'produce':
        with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as outputs:
            sha, tree = subprocess.check_output(['git', 'rev-parse', 'HEAD', 'HEAD^{tree}'], text=True).split()
            if sha != context[1]:
                raise ValueError('Web producer checkout mismatch')
            stamp = receipt(Path(path), *context)
            print('receipt=' + stamp, file=outputs)
            print('tree=' + tree, file=outputs)
            print('digest=' + stamp.split(':')[-1], file=outputs)
    elif mode == 'verify':
        verify(Path(path), os.environ['WEB_RECEIPT'], *context)
    else:
        raise SystemExit('expected produce or verify')
