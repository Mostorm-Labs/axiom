"""Private, one-shot AutoSign queue for the two tested Windows PE images."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess

from ci01 import qualified


def regular(path):
    if (not path.is_file() or path.is_symlink() or path.is_junction()
            or path.stat().st_nlink != 1 or path.resolve() != path):
        raise ValueError('Expected isolated regular file')


def check_image(original, signed, dll):
    # MSVC x64 PE32+. Only checksum, security directory and appended certificate may change.
    offset = struct.unpack_from('<I', original, 60)[0]
    optional = offset + 24
    checksum = optional + 64
    security = optional + 112 + 4*8
    if (original[:2] != b'MZ' or offset < 64 or original[offset:offset+6] != b'PE\0\0\x64\x86'
            or bool(original[offset+23] & 0x20) != dll or original[optional:optional+2] != b'\x0b\x02'
            or original[security:security+8] != bytes(8)):
        raise ValueError('Expected unsigned x64 PE of the requested kind')
    if signed is None:
        return
    start, size = struct.unpack_from('<II', signed, security)
    if (size < 8 or start != (len(original)+7)//8*8 or start+size != len(signed)
            or signed[:checksum] != original[:checksum]
            or signed[checksum+4:security] != original[checksum+4:security]
            or signed[security+8:start] != original[security+8:].ljust(start-security-8, b'\0')):
        raise ValueError('AutoSign did not preserve the tested executable')


def powershell(args, directory):
    e = os.environ
    system = Path(e['SystemRoot'])/'System32'
    env = {k:e[k] for k in ('SystemRoot','USERPROFILE','APPDATA','LOCALAPPDATA','RUNNER_TEMP',
                            'GITHUB_RUN_ID','GITHUB_JOB','GITHUB_REF','RUNNER_NAME','COMPUTERNAME',
                            'WINDOWS_SIGNER_SHA256','AXIOM_AUTOSIGN_SHA256')}
    env.update(TEMP=str(directory), TMP=str(directory), PATH=str(system), ComSpec=str(system/'cmd.exe'))
    result = subprocess.run([system/'WindowsPowerShell/v1.0/powershell.exe','-NoProfile','-NonInteractive',*args],
                            cwd=directory, env=env, stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if result.returncode:
        raise RuntimeError('AutoSign or signature verification failed')


def invoke(directory):
    powershell(['-File', Path(__file__).with_suffix('.ps1').resolve()], directory)


def verify(path):
    powershell(['-Command', r"""
$ErrorActionPreference = 'Stop'
$s = Get-AuthenticodeSignature -LiteralPath (Join-Path $PWD.Path 'TARGET')
if ($s.Status -ne 'Valid' -or $s.SignatureType -ne 'Authenticode' -or !$s.TimeStamperCertificate) { exit 1 }
$hash = [Security.Cryptography.SHA256]::Create().ComputeHash($s.SignerCertificate.RawData)
if ([BitConverter]::ToString($hash).Replace('-', '') -ine $env:WINDOWS_SIGNER_SHA256) { exit 1 }
""".replace('TARGET', path.name)], path.parent)


def sign_pair(root, repo, expected):
    e = os.environ
    if (not qualified(e) or not re.fullmatch('[a-fA-F0-9]{64}', e.get('WINDOWS_SIGNER_SHA256',''))
            or root != Path(e['RUNNER_TEMP'])/('sdk-'+e['GITHUB_RUN_ID'])
            or repo != Path(e['GITHUB_WORKSPACE'])/('w'+e['GITHUB_RUN_ID'])
            or any(p.resolve() != p for p in (root, repo))):
        raise ValueError('Unexpected signing scope')
    paths = (root/'packet/install/bin/axiom.dll', repo/'out/b/demo/axiom_example.exe')
    stage = root/'autosign'
    stage.mkdir()
    # Only a newly created run-local directory is eligible for cleanup.
    try:
        for path in paths:
            regular(path)
            payload = path.read_bytes()
            if hashlib.sha256(payload).hexdigest() != expected[path.name]:
                raise ValueError('Signing input changed')
            check_image(payload, None, path.suffix == '.dll')
            (stage/path.name).write_bytes(payload)
        invoke(stage)
        queue = stage/'private/all_files'
        if queue.resolve() != queue or set(queue.iterdir()) != {queue/p.name for p in paths}:
            raise ValueError('Unexpected AutoSign output set')
        verified = {}
        for path in paths:
            output = queue/path.name
            regular(output)
            try:
                payload = (stage/path.name).read_bytes()
                if hashlib.sha256(payload).hexdigest() != expected[path.name]:
                    raise ValueError('Staged input changed')
                signed = output.read_bytes()
                check_image(payload, signed, path.suffix == '.dll')
                verify(output)
                if output.read_bytes() != signed:
                    raise ValueError('Signed file changed during verification')
                verified[path] = signed
                print('Verified AutoSign signature and timestamp for', path.name)
            except (RuntimeError, ValueError, struct.error):
                print('Missing, unsupported or invalid AutoSign result for', path.name)
        if len(verified) != 2:
            raise ValueError('Both tested binaries require valid signatures')
        for path, signed in verified.items():
            regular(path)
            path.write_bytes(signed)
    finally:
        shutil.rmtree(stage)
