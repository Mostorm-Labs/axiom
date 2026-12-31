"""Public synthetic fixture for the Windows-to-Linux encrypted handoff CI."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
from unittest.mock import patch
import zipfile

from tools.release import age_tool, exchange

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
    # Exercise the actual per-run Windows root and sealing path. All inputs,
    # including the recipient, are synthetic and confined to this hosted job.
    repo = Path(__file__).resolve().parents[3]
    data = root / 'program-data'
    data.mkdir()
    env_file, out_file = root / 'workspace-env', root / 'workspace-output'
    env = dict(os.environ, ProgramData=str(data), RUNNER_NAME='windows-ci-01',
               GITHUB_JOB='build-windows', GITHUB_RUN_ID=CONTEXT['run'],
               GITHUB_RUN_ATTEMPT=str(CONTEXT['attempt']), GITHUB_SHA=CONTEXT['sha'],
               GITHUB_ENV=str(env_file), GITHUB_OUTPUT=str(out_file),
               AXIOM_UI_SID='S-1-5-21-1-2-3-9001',
               AXIOM_RECIPIENT=(root / 'recipient').read_text().strip())
    script = repo / '.github/desktop/windows-work-root.ps1'
    shell = Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe'
    subprocess.run([shell, '-NoProfile', '-NonInteractive', '-File', script, 'create'], env=env, check=True)
    workspace = next(line.split('=', 1)[1] for line in env_file.read_text(encoding='utf-8-sig').splitlines()
                     if line.startswith('AXIOM_WINDOWS_RUN_ROOT='))
    env['AXIOM_WINDOWS_RUN_ROOT'] = workspace
    private = Path(workspace)
    try:
        for name, data_bytes in FILES.items():
            (private / name).write_bytes(data_bytes)
        with patch.dict(os.environ, env, clear=True), patch.object(exchange, 'binding', return_value=CONTEXT):
            exchange.seal('windows', CONTEXT['digests'], private)
        with zipfile.ZipFile(root / 'packet.zip', 'x') as archive:
            archive.write(private / ('sealed-' + CONTEXT['run']) / 'sealed.age', 'sealed.age')
    finally:
        subprocess.run([shell, '-NoProfile', '-NonInteractive', '-File', script, 'cleanup'], env=env, check=True)
        if private.exists():
            raise ValueError('Synthetic workspace cleanup failed')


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
