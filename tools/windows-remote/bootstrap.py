#!/usr/bin/env python3
"""Send Axiom's pinned axfoundation bundle from the SSH initiator."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import uuid
from zipfile import ZipFile


SSH_OPTIONS = ['-o', 'BatchMode=yes', '-o', 'StrictHostKeyChecking=yes', '-o', 'ConnectTimeout=8',
               '-o', 'ServerAliveInterval=15', '-o', 'ServerAliveCountMax=4']
LOCK = Path(__file__).with_name('axfoundation.lock.json')


def quote_ps(value):
    return "'" + value.replace("'", "''") + "'"


def run_powershell(host, script, options):
    encoded = base64.b64encode(script.encode('utf-16le')).decode('ascii')
    subprocess.run(['ssh', '-T', *options, host, 'powershell.exe', '-NoProfile', '-NonInteractive',
                    '-ExecutionPolicy', 'Bypass', '-EncodedCommand', encoded], check=True)


def verify_sha256(file, expected):
    with file.open('rb') as stream:
        if hashlib.file_digest(stream, 'sha256').hexdigest() != expected:
            raise ValueError(f'{file.name} does not match the axfoundation pin')


def build_pinned_bundle(pin, directory):
    revision = pin['sourceRevision']
    source = directory / 'source.zip'
    url = f'https://codeload.github.com/Mostorm-Labs/axfoundation/zip/{revision}'
    with urllib.request.urlopen(url, timeout=45) as response, source.open('wb') as stream:
        shutil.copyfileobj(response, stream)
    verify_sha256(source, pin['sourceArchiveSha256'])
    with ZipFile(source) as archive:
        archive.extractall(directory)
    builder = directory / f'axfoundation-{revision}/windows-remote-dev/tools/build_release.py'
    subprocess.run([sys.executable, str(builder), 'build', '--output', str(directory)], check=True)
    return directory / f"axfoundation-windows-remote-dev-{pin['version']}.zip"


def upload(host, file, remote, transfer, options):
    if transfer == 'sftp':
        local = file.as_posix()
        if any(char in local + remote for char in '\r\n"'):
            raise ValueError('The archive path cannot be quoted for SFTP')
        subprocess.run(['sftp', *options, '-b', '-', host], input=f'put "{local}" "{remote}"\n',
                       text=True, check=True)
    else:
        subprocess.run(['scp', *options, str(file), f'{host}:{remote}'], check=True)


def bootstrap(host, pin, archive, transfer, root, registration, ssh_options, upload_directory):
    # A unique SSH-home path avoids collisions between bootstrap attempts and lets
    # Windows OpenSSH transport work even when the system Temp is elsewhere.
    name = f'axiom-axfoundation-{uuid.uuid4().hex}'
    remote = name + '.zip'
    archive_ps = f"Join-Path $env:USERPROFILE {quote_ps(remote)}"
    if upload_directory:
        remote = upload_directory.rstrip('/\\').replace('\\', '/') + '/' + remote
        archive_ps = quote_ps(remote)
    options = ' -Json -ExpectedVersion ' + quote_ps(pin['version'])
    if root is not None:
        options += ' -Root ' + quote_ps(root)
    if registration is not None:
        options += ' -RegistrationDirectory ' + quote_ps(registration)
    upload(host, archive, remote, transfer, ssh_options)
    run_powershell(host, f"""
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$archive = {archive_ps}
$tempRoot = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path.TrimEnd('\')
$stage = Join-Path $tempRoot {quote_ps(name)}
$created = $false
try {{
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash -ine {quote_ps(pin['archiveSha256'])}) {{
        throw 'The transferred axfoundation ZIP does not match the Axiom pin.'
    }}
    New-Item -ItemType Directory -Path $stage | Out-Null
    $created = $true
    Expand-Archive -LiteralPath $archive -DestinationPath $stage
    $entry = Join-Path $stage 'bootstrap.ps1'
    & $entry{options}
    exit $LASTEXITCODE
}} finally {{
    Remove-Item -LiteralPath $archive
    if ($created) {{
        $item = Get-Item -LiteralPath $stage -Force
        if ($item.FullName -eq $stage -and $item.Parent.FullName -eq $tempRoot -and
            !($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {{
            Remove-Item -LiteralPath $item.FullName -Recurse
        }}
    }}
}}
""", ssh_options)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host', help='SSH alias or user@hostname with a verified host key')
    parser.add_argument('--root', help='Explicit registered Windows development directory')
    parser.add_argument('--registration-directory', help='Explicit axfoundation registration directory for a lab')
    parser.add_argument('--transfer', choices=('scp', 'sftp'), default='scp')
    parser.add_argument('--ssh-config', type=Path, help='Use a specific SSH configuration file')
    parser.add_argument('--upload-directory', help='Existing Windows directory for the temporary bundle upload')
    parser.add_argument('--archive', type=Path, help='Previously downloaded copy of the pinned bundle')
    args = parser.parse_args()
    if not re.fullmatch(r'[a-zA-Z0-9_][a-zA-Z0-9_.@-]*', args.host):
        parser.error('Use an SSH hostname, alias or user@hostname')
    pin = json.loads(LOCK.read_text(encoding='utf-8'))
    with tempfile.TemporaryDirectory(prefix='axiom-axfoundation-') as temp:
        archive = args.archive.resolve(strict=True) if args.archive else build_pinned_bundle(pin, Path(temp))
        verify_sha256(archive, pin['archiveSha256'])
        options = ['-F', str(args.ssh_config), *SSH_OPTIONS] if args.ssh_config else SSH_OPTIONS
        bootstrap(args.host, pin, archive, args.transfer, args.root, args.registration_directory,
                  options, args.upload_directory)


if __name__ == '__main__':
    main()
