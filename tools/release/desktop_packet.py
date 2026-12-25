"""The desktop receives only a separately encrypted copy of the hosted test inputs."""
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import zipfile

from tools.release import exchange, local_delivery
from tools.release.exchange import require
from tools.release.version_identity import read_identity


def recipient():
    with tempfile.TemporaryDirectory() as tmp:
        key = exchange.public_recipient(exchange.install(Path(tmp)))
    require(key != os.environ['RELEASE_RECIPIENT'])
    return key


def inspect(root):
    receipt = json.loads(os.environ['WINDOWS_RECEIPT'])
    files = receipt['digests']
    require(set(files) == local_delivery.ROLES['windows']
            and receipt == dict(local_delivery.identity(), role='windows', digests=files,
                                authenticode='not-performed'))
    context = exchange.binding('windows', files)
    require(context['tag'] == local_delivery.unsigned_windows_tag() and context['build'] == os.environ['AXIOM_BUILD_NUMBER'])
    with zipfile.ZipFile(root/'request.zip') as packet:
        names = packet.namelist()
        require(len(names) == len(set(names)) and packet.getinfo('request.json').file_size < 4096)
        request = json.loads(packet.read('request.json'))
        for name, digest in [(f'packages/{n}', d) for n, d in files.items()] + [
                ('install/bin/axiom.dll', request['dll']),
                ('adapter/axiom_windows_public_adapter_tests.exe', request['adapter'])]:
            with packet.open(name) as member:
                require(hashlib.file_digest(member, 'sha256').hexdigest() == digest)
        require(request == dict(run=context['run'], parent=context['run'], attempt='1',
                                revision=context['sha'], workflow=context['sha'],
                                build=read_identity(local_delivery.REPO)['displayVersion'],
                                dll=request['dll'], adapter=request['adapter']))
    return request


def run(mode, output):
    e = os.environ
    if mode == 'ready':
        print('recipient=' + recipient(), file=output)
        return
    root = Path(e['ROOT'])
    require(re.fullmatch('age1[a-z0-9]{58}', e['RELEASE_RECIPIENT']))
    if mode == 'seal':
        require(e['AXIOM_RECIPIENT'] != e['RELEASE_RECIPIENT'])
        request = inspect(root)
        digest = exchange.digest(root/'request.zip')
        exchange.seal('desktop', {'request.zip': digest}, root)
        print('packet=' + digest, 'dll=' + request['dll'], sep='\n', file=output)
    elif mode == 'receive':
        exchange.restore({'desktop': ({'request.zip': e['PACKET_DIGEST']}, e['DESKTOP_ARTIFACT'])}, root)
        request = inspect(root)
        require(request['dll'] == e['HOSTED_DLL'])
        (root/'packet').mkdir()
        (root/'packet/request.json').write_text(json.dumps(request), encoding='ascii')
    else:
        raise ValueError('Unexpected desktop operation')


if __name__ == '__main__':
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        run(sys.argv[1], output)
