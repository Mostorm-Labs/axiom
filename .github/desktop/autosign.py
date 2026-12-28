"""Private, one-shot AutoSign queue for the two tested Windows PE images."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import sys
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
                            'WINDOWS_SIGNER_SHA256')}
    env.update(TEMP=str(directory), TMP=str(directory), PATH=str(system), ComSpec=str(system/'cmd.exe'))
    label = 'batch' if args[0] == '-File' else ('DLL' if 'axiom.dll' in args[1] else 'EXE')
    try:
        result = subprocess.run([system/'WindowsPowerShell/v1.0/powershell.exe','-NoProfile','-NonInteractive',*args],
                                cwd=directory, env=env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except OSError:
        print('AutoSign', label, 'process-start-failed')
        raise RuntimeError('PowerShell start failed') from None
    stages = ({31:'script-preflight',32:'certificate',33:'private-stage',34:'snapshot',
               35:'tool-copy',36:'queue',37:'working-directory',38:'cmd-launch',39:'batch-nonzero',
               40:'location-cleanup'} if label == 'batch' else
              {51:'signature-query',52:'authenticode',53:'timestamp',54:'signer'})
    if result.returncode:
        print('AutoSign', label, stages.get(result.returncode, 'startup-or-unclassified'))
        raise RuntimeError('Signing subprocess failed')
    print('AutoSign', label, 'batch-ok' if label == 'batch' else 'signature-and-timestamp-ok')


def invoke(directory):
    powershell(['-File', Path(__file__).with_suffix('.ps1').resolve()], directory)


def verify(path):
    powershell(['-Command', r"""
$ErrorActionPreference = 'Stop'
try { $s = Get-AuthenticodeSignature -LiteralPath (Join-Path $PWD.Path 'TARGET') } catch { exit 51 }
if ($s.Status -ne 'Valid' -or $s.SignatureType -ne 'Authenticode') { exit 52 }
if (!$s.TimeStamperCertificate) { exit 53 }
$hash = [Security.Cryptography.SHA256]::Create().ComputeHash($s.SignerCertificate.RawData)
if ([BitConverter]::ToString($hash).Replace('-', '') -ine $env:WINDOWS_SIGNER_SHA256) { exit 54 }
""".replace('TARGET', path.name)], path.parent)


def sign_pair(root, repo, expected):
    e = os.environ
    if (not qualified(e) or not re.fullmatch('[a-fA-F0-9]{64}', e.get('WINDOWS_SIGNER_SHA256',''))
            or root != Path(e['RUNNER_TEMP'])/('sdk-'+e['GITHUB_RUN_ID'])
            or repo != Path(e['GITHUB_WORKSPACE'])/('w'+e['GITHUB_RUN_ID'])
            or any(p.resolve() != p for p in (root, repo))):
        raise ValueError('Unexpected signing scope')
    paths = (root/'packet/install/bin/axiom.dll', repo/'out/b/demo/axiom_example.exe')
    _batch(root, paths, expected, product=True)


def _batch(root, paths, expected, *, product):
    stage = root/'autosign'
    if tuple(p.name for p in paths) != ('axiom.dll','axiom_example.exe'):
        raise ValueError('Unexpected pair')
    if not product and any(p.parent != root for p in paths):
        raise ValueError('Unexpected fixture root')
    stage.mkdir()
    # Only a newly created run-local directory is eligible for cleanup.
    try:
        print('AutoSign staging pair', flush=True)
        for path in paths:
            regular(path)
            payload = path.read_bytes()
            if hashlib.sha256(payload).hexdigest() != expected[path.name]:
                raise ValueError('Signing input changed')
            check_image(payload, None, path.suffix == '.dll')
            (stage/path.name).write_bytes(payload)
        print('AutoSign inputs staged', flush=True)
        invoke(stage)
        queue = stage/'private/all_files'
        if queue.resolve() != queue or set(queue.iterdir()) != {queue/p.name for p in paths}:
            raise ValueError('Unexpected AutoSign output set')
        print('AutoSign output set ok')
        verified = {}
        for path in paths:
            output = queue/path.name
            try:
                regular(output)
                payload = (stage/path.name).read_bytes()
                if hashlib.sha256(payload).hexdigest() != expected[path.name]:
                    raise ValueError('Staged input changed')
                signed = output.read_bytes()
                check_image(payload, signed, path.suffix == '.dll')
                verify(output)
                if output.read_bytes() != signed:
                    raise ValueError('Signed file changed during verification')
                verified[path] = signed
                print('AutoSign verified', 'DLL' if path.suffix == '.dll' else 'EXE')
            except (RuntimeError, ValueError, struct.error, OSError):
                print('AutoSign invalid result', 'DLL' if path.suffix == '.dll' else 'EXE')
        if len(verified) != 2:
            raise ValueError('Both tested binaries require valid signatures')
        if not product:
            return
        for path, signed in verified.items():
            regular(path)
            path.write_bytes(signed)
    finally:
        failed = sys.exc_info()[0] is not None
        try:
            shutil.rmtree(stage)
            print('AutoSign cleanup ok')
        except Exception:
            print('AutoSign cleanup failed')
            if not failed:
                raise RuntimeError('Signing cleanup failed') from None
