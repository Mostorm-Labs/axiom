"""Exchange only public TLS certificates and verified digests through job outputs."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys
import subprocess
import ipaddress
import base64
import secrets
import tarfile
import tempfile
import zipfile

from tools.release.consumer_package import (
    package_fonts, verify_release,
)
from tools.release.preview_package import sha256
from tools.release.mcp_package import ARCHIVE as MCP_ARCHIVE
from tools.release.version_identity import manifest_identity, read_identity, validate_manifest

REPO = Path(__file__).resolve().parents[2]
ROLES = {
    'windows': {'axiom-sdk-windows.zip', 'axiom-demo-windows.zip'},
    'web': {MCP_ARCHIVE, 'axiom-sdk-js.zip', 'axiom-demo-web.zip', 'axiom-font-assets.zip'},
    'apple': {'axiom-sdk-ios.zip', 'axiom-sdk-macos.zip', 'axiom-sdk-android-arm64-v8a.zip',
              'axiom-sdk-android-x86_64.zip'},
    'winrn': set(),
}
RN = {'winrn': ['-windows'], 'apple': ['', '-ios', '-macos', '-android']}


def rn_names(role, build):
    return {f'mostorm-axiom-react-native{suffix}-{build["version"]}.tgz':
            f'@mostorm/axiom-react-native{suffix}' for suffix in RN.get(role, [])}


def check_tarball(path, name, revision, build):
    with tarfile.open(path, 'r:gz') as archive:
        files = {}
        for entry in archive:
            if (not entry.isfile() or not entry.name.startswith('package/') or '..' in Path(entry.name).parts
                    or '\\' in entry.name or entry.name in files):
                raise ValueError('Unsafe package member')
            files[entry.name] = hashlib.file_digest(archive.extractfile(entry), 'sha256').hexdigest()
        package = json.load(archive.extractfile('package/package.json'))
        manifest = json.load(archive.extractfile('package/manifest.json'))
        if (package['name'] != name or package['version'] != build['version']
                or package['buildNumber'] != build['buildNumber'] or package.get('private') is not False
                or manifest['source_revision'] != revision or validate_manifest(manifest) != build):
            raise ValueError('Wrong RN package identity')
        for member, digest in manifest['files'].items():
            if files.get('package/' + member) != digest:
                raise ValueError(f'Missing or changed packed member {member}')


def identity():
    return dict(run=os.environ['GITHUB_RUN_ID'], revision=os.environ['GITHUB_SHA'],
                **manifest_identity(read_identity(REPO)))


def stage_path():
    run = os.environ['GITHUB_RUN_ID']
    if not re.fullmatch('[1-9][0-9]*', run):
        raise ValueError('Unexpected run')
    # The runner clears _temp between jobs. Other checkouts may clean all of
    # GITHUB_WORKSPACE. Keep this run's files in their own sibling of _temp.
    temp = Path(os.environ['RUNNER_TEMP'])
    portable = os.getenv('PORTABLE') == 'true'
    if portable and os.getenv('RUNNER_ENVIRONMENT') != 'github-hosted':
        raise ValueError('Portable transfers require a hosted runner')
    folder = (temp if portable else temp.parent) / ('axiom-delivery-' + run)
    folder.mkdir(mode=0o700, exist_ok=True)
    if folder.is_symlink() or folder.is_junction():
        raise ValueError('Unexpected release handoff')
    return folder


def endpoints():
    interface = subprocess.check_output(['/sbin/route', '-n', 'get', 'default'], text=True)
    default = re.search(r'interface: (\w+)', interface).group(1)
    addresses = []
    for name in dict.fromkeys([default, 'en0']):
        value = subprocess.run(['/usr/sbin/ipconfig', 'getifaddr', name], text=True, capture_output=True)
        if value.returncode == 0:
            addr = ipaddress.IPv4Address(value.stdout.strip())
            if any(addr in ipaddress.ip_network(block) for block in ('10.0.0.0/8','172.16.0.0/12','192.168.0.0/16')):
                addresses.append(str(addr))
    if not addresses:
        raise ValueError('No private IPv4 interface')
    return dict(hosts=list(dict.fromkeys(addresses)), port=49152+secrets.randbelow(16384))


def certificate(role, folder):
    # Only the public leaf certificate goes into Actions job outputs.
    if os.name == 'nt':
        git = Path(subprocess.check_output(['git','--exec-path'], text=True).strip()).parents[2]
        openssl = next(path for path in [git/'usr/bin/openssl.exe', git/'mingw64/bin/openssl.exe'] if path.is_file())
    else:
        openssl = '/usr/bin/openssl'
    name = f'axiom-{role}-{os.environ["GITHUB_RUN_ID"]}.invalid'
    folder.mkdir(mode=0o700)
    subprocess.run([str(openssl), 'req', '-newkey', 'rsa:2048', '-x509', '-nodes', '-days', '1',
                    '-subj', '/CN='+name, '-addext', 'subjectAltName=DNS:'+name,
                    '-addext', 'basicConstraints=critical,CA:FALSE',
                    '-addext', 'extendedKeyUsage='+('serverAuth' if role=='web' else 'clientAuth'),
                    '-out', 'cert.pem', '-keyout', 'key.pem'], cwd=folder, check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return base64.b64encode((folder/'cert.pem').read_bytes()).decode('ascii')


def save(path, digest):
    target = stage_path()/path.name
    with path.open('rb') as src, target.open('xb') as dst:
        shutil.copyfileobj(src, dst)
    if sha256(target) != digest:
        raise ValueError('Handoff changed the file')


def verify_authenticode(stream, suffix):
    """Verify the actual shipped binary, never a detached claim from a build step."""
    pin = os.getenv('WINDOWS_SIGNER_SHA256', '')
    if not re.fullmatch('[0-9a-fA-F]{64}', pin):
        raise ValueError('Missing qualified Windows signer')
    with tempfile.TemporaryDirectory() as folder:
        target = Path(folder) / ('payload' + suffix)
        with target.open('xb') as output:
            shutil.copyfileobj(stream, output)
        system = Path(os.environ['SystemRoot'])
        exe = system / 'System32/WindowsPowerShell/v1.0/powershell.exe'
        script = """
$ErrorActionPreference = 'Stop'
$s = Get-AuthenticodeSignature -LiteralPath $env:PAYLOAD
if ($s.Status -ne 'Valid' -or $s.SignatureType -ne 'Authenticode') { throw 'Invalid embedded signature' }
$hash = [Security.Cryptography.SHA256]::Create().ComputeHash($s.SignerCertificate.RawData)
if ([BitConverter]::ToString($hash).Replace('-', '') -ine $env:PIN) { throw 'Unexpected Windows signer' }
"""
        subprocess.run([str(exe), '-NoProfile', '-NonInteractive', '-Command', script], check=True,
                       env={'SystemRoot': str(system), 'TEMP': folder, 'TMP': folder,
                            'PAYLOAD': str(target), 'PIN': pin})


def verify_windows_payloads(role, files):
    if role == 'winrn':
        path, = files.values()
        with tarfile.open(path, 'r:gz') as archive:
            with archive.extractfile('package/native/windows/bin/axiom.dll') as payload:
                verify_authenticode(payload, '.dll')
    elif role == 'windows':
        for name, members in [('axiom-sdk-windows.zip', ['bin/axiom.dll']),
                              ('axiom-demo-windows.zip', ['axiom.dll', 'axiom_example.exe'])]:
            with zipfile.ZipFile(files[name]) as archive:
                for member in members:
                    if archive.namelist().count(member) != 1:
                        raise ValueError('Expected one Windows payload')
                    with archive.open(member) as payload:
                        verify_authenticode(payload, Path(member).suffix)


def record(role):
    build = read_identity(REPO)
    revision = os.environ['GITHUB_SHA']
    if role == 'windows':
        directory = Path(os.environ['ROOT'])/'packet/packages'
    elif role == 'web':
        directory = Path('out/preview-assets')
        package_fonts(REPO, directory, revision)
    else:
        directory = Path('out/native-release-assets')
    files = {path.name: path for path in directory.glob('*.zip')}
    if role == 'web':
        files[MCP_ARCHIVE] = directory/MCP_ARCHIVE
    if set(files) != ROLES[role]:
        raise ValueError(f'Unexpected {role} file set')
    digests = {name: sha256(path) for name, path in files.items()}
    for filename, name in rn_names(role, build).items():
        path = Path('out/rn-tarballs')/filename
        check_tarball(path, name, revision, build)
        files[filename] = path
        digests[filename] = sha256(path)
    if os.getenv('PORTABLE') == 'true' and os.getenv('DELIVER') == 'true':
        verify_windows_payloads(role, files)
    with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as summary:
        for filename, path in sorted(files.items()):
            if os.environ.get('DELIVER') == 'true':
                save(path, digests[filename])
            print(f'- {filename} SHA256 `{digests[filename]}`', file=summary)
            print(f'::notice::Verified {filename} SHA256 {digests[filename]}')
    receipt = dict(identity(), role=role, digests=digests)
    if os.environ.get('DELIVER') == 'true' and role != 'apple' and os.getenv('PORTABLE') != 'true':
        receipt['cert'] = certificate(role, stage_path()/'tls')
        if role == 'web':
            receipt.update(endpoints())
    with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
        print(role+'='+json.dumps(receipt, separators=(',', ':')), file=output)


def combine(receipts, output):
    expected = identity()
    build = read_identity(REPO)
    files = {}
    if receipts.keys() != ROLES.keys():
        raise ValueError('Incomplete build')
    for role, data in receipts.items():
        if data['role'] != role or any(data[k] != v for k, v in expected.items()):
            raise ValueError('Receipt belongs to a different run, revision or build')
        if (set(data['digests']) != ROLES[role] | rn_names(role, build).keys()
                or not all(re.fullmatch('[0-9a-f]{64}', d) for d in data['digests'].values())):
            raise ValueError('Incomplete or invalid package receipt')
        files.update(data['digests'])
    restore(files, output)
    verify_release(output, expected['revision'], build)
    for role in RN:
        for name, package in rn_names(role, build).items():
            check_tarball(output/name, package, expected['revision'], build)
    for name in ('SHA256SUMS', 'release.json'):
        files[name] = sha256(output/name)
        if os.getenv('PORTABLE') == 'true':
            from tools.release.portable_delivery import current
            current('PUT', output/name, 'delivery')
        else:
            save(output/name, files[name])
    return files


def restore(files, output):
    output.mkdir(parents=True)
    for name, digest in files.items():
        if not re.fullmatch('[a-zA-Z0-9_.-]+', name) or name.startswith('.'):
            raise ValueError('Unexpected delivery filename')
        source = stage_path()/name
        if os.getenv('PORTABLE') == 'true':
            from tools.release.portable_delivery import current
            current('GET', source, 'delivery', digest)
        if source.is_symlink() or not source.is_file():
            raise ValueError('Missing delivery file')
        with source.open('rb') as src, (output/name).open('xb') as dst:
            shutil.copyfileobj(src, dst)
        if sha256(output/name) != digest:
            raise ValueError(f'Changed delivery file {name}')


if __name__ == '__main__':
    if sys.argv[1] == 'collect':
        result = combine({role: json.loads(os.environ[role.upper()+'_RECEIPT']) for role in ROLES},
                         Path('out/verified'))
        print(f"::notice::Verified 9 release ZIPs, 5 RN packages and MCP for {identity()}")
        with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as f:
            print('files='+json.dumps(result, separators=(',', ':')), file=f)
    elif sys.argv[1] == 'upload':
        from tools.release.portable_delivery import current
        receipt = json.loads(os.environ['RECEIPT'])
        role = receipt['role']
        if (any(receipt[k] != v for k, v in identity().items())
                or set(receipt['digests']) != ROLES[role] | rn_names(role, read_identity(REPO)).keys()):
            raise ValueError('Unexpected upload receipt')
        for name, digest in receipt['digests'].items():
            path = stage_path()/name
            if path.is_symlink() or sha256(path) != digest:
                raise ValueError('Package changed before upload')
            current('PUT', path, 'delivery')
    elif sys.argv[1] == 'restore':
        restore(json.loads(os.environ['DELIVERY_FILES']), Path(sys.argv[2]))
    else:
        record(sys.argv[1])
