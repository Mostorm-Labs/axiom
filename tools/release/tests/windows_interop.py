"""Public synthetic fixture for the Windows-to-Linux encrypted handoff CI."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
from unittest.mock import patch
import zipfile

from tools.release import age_tool, exchange, windows_age_library

FILES = {'axiom-demo-windows.zip': b'synthetic demo\n', 'axiom-sdk-windows.zip': b'synthetic sdk\n'}
CONTEXT = dict(repository=1306396623, run='42', tag='refs/tags/v2.0.0', attempt=1,
               sha='a' * 40, contract={'synthetic': True}, build='17', role='windows',
               digests={name: hashlib.sha256(data).hexdigest() for name, data in FILES.items()})


def installed(root):
    root.mkdir()
    return age_tool.install(root)


def prepare(root):
    binary = installed(root / 'tools')
    keygen = binary.with_name('age-keygen')
    subprocess.run([keygen, '-pq=false', '-o', root / 'identity'], check=True, stderr=subprocess.DEVNULL)
    public = subprocess.check_output([keygen, '-y', root / 'identity'])
    (root / 'recipient').write_bytes(public)


def encrypt(root):
    packet = root / 'payload.tar'
    (root / 'binding.json').write_text(json.dumps(CONTEXT, sort_keys=True))
    with tarfile.open(packet, 'x') as tar:
        tar.add(root / 'binding.json', 'binding.json')
        for name, data in sorted(FILES.items()):
            path = root / name
            path.write_bytes(data)
            tar.add(path, name, recursive=False)
    windows_age_library.encrypt(packet, root / 'sealed.age', (root / 'recipient').read_text().strip())
    with zipfile.ZipFile(root / 'packet.zip', 'x') as archive:
        archive.write(root / 'sealed.age', 'sealed.age')


def verify(root):
    binary = installed(root / 'tools')
    identity = next(line for line in (root / 'identity').read_text().splitlines() if line.startswith('AGE-SECRET-KEY-'))
    def fetch(context, receipt, target):
        shutil.copyfile(root / 'packet.zip', target)
    with patch.dict('os.environ', {'AXIOM_SEALED_IDENTITY': identity}), patch.object(exchange, 'fetch', fetch):
        contexts = (CONTEXT, dict(CONTEXT, attempt=2), dict(CONTEXT, sha='b' * 40),
                    dict(CONTEXT, build='18'), dict(CONTEXT, tag='refs/tags/v2.0.1'))
        for index, context in enumerate(contexts):
            output = root / f'output-{index}'
            output.mkdir()
            scratch = root / f'scratch-{index}'
            scratch.mkdir()
            if index:
                try:
                    exchange.restore_packet(context, 'fixture', output, binary, scratch)
                except ValueError:
                    continue
                raise AssertionError('wrong batch identity accepted')
            exchange.restore_packet(context, 'fixture', output, binary, scratch)
            assert {p.name: p.read_bytes() for p in output.iterdir()} == FILES
        with zipfile.ZipFile(root / 'packet.zip') as archive:
            cipher = bytearray(archive.read('sealed.age'))
        cipher[-1] ^= 1
        with zipfile.ZipFile(root / 'tampered.zip', 'x') as archive:
            archive.writestr('sealed.age', cipher)
        def fetch_tampered(context, receipt, target):
            shutil.copyfile(root / 'tampered.zip', target)
        output, scratch = root / 'tampered-output', root / 'tampered-scratch'
        output.mkdir()
        scratch.mkdir()
        with patch.object(exchange, 'fetch', fetch_tampered):
            try:
                exchange.restore_packet(CONTEXT, 'fixture', output, binary, scratch)
            except subprocess.CalledProcessError:
                assert not any(output.iterdir())
            else:
                raise AssertionError('tampered ciphertext accepted')


if __name__ == '__main__':
    operation, directory = sys.argv[1:]
    {'prepare': prepare, 'encrypt': encrypt, 'verify': verify}[operation](Path(directory))
