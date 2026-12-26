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
from tools.release.registry_preflight import release_plan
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


def include_rn():
    # Keep standalone validation independent of the signed SDK publication plan.
    return ('/rn-sdk-release.yml@' in os.getenv('GITHUB_WORKFLOW_REF', '')
            or 'reactNative' in release_plan(REPO))


def include_mcp():
    return 'mcp' in release_plan(REPO)


def delivery_roles():
    roles = {name: files.copy() for name, files in ROLES.items()}
    if not include_rn():
        del roles['winrn']
    if not include_mcp():
        roles['web'].remove(MCP_ARCHIVE)
    return roles


def rn_names(role, build):
    if not include_rn():
        return {}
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


def unsigned_windows_tag():
    if 'unsignedWindows' in release_plan(REPO):
        return 'refs/tags/v' + read_identity(REPO)['version']
    return None


WINDOWS_HOSTS = {'windows': 'windows-ci-02', 'winrn': 'windows-ci-01'}


def windows_signing_required(role):
    """Only this tag uses hosted, unsigned Windows producers. Other tags retain the original signing policy."""
    e = os.environ
    if (role not in WINDOWS_HOSTS
            or e.get('RUNNER_OS') != 'Windows' or e.get('RUNNER_ARCH') != 'X64'
            or e.get('GITHUB_REPOSITORY_ID') != '1306396623' or e.get('GITHUB_EVENT_NAME') != 'push'
            or e.get('GITHUB_REF_PROTECTED') != 'true' or e.get('GITHUB_RUN_ATTEMPT') != '1'
            or not re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+', e.get('GITHUB_REF', ''))
            or e.get('GITHUB_WORKFLOW_REF') != 'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@' + e['GITHUB_REF']
            or e.get('AXIOM_BUILD_NUMBER') != e['GITHUB_RUN_NUMBER']):
        raise ValueError('Unqualified signing request')
    if e['GITHUB_REF'] != unsigned_windows_tag():
        if e.get('RUNNER_ENVIRONMENT') != 'self-hosted' or e.get('RUNNER_NAME') != WINDOWS_HOSTS[role]:
            raise ValueError('Unqualified signing host')
        return True
    if (e.get('RUNNER_ENVIRONMENT') != 'github-hosted'
            or e.get('GITHUB_JOB') != 'build-windows'
            or e.get('GITHUB_REPOSITORY') != 'Mostorm-Labs/axiom' or e.get('PORTABLE') != 'true'
            or e.get('DELIVER') != 'true' or not re.fullmatch('age1[a-z0-9]{58}', e.get('AXIOM_RECIPIENT', ''))):
        raise ValueError('Unexpected unsigned Windows producer')
    return False


def sign_windows(role, path):
    """Return whether this release applied Authenticode, preserving existing bytes otherwise."""
    if not path.is_file() or path.is_symlink() or path.name not in ('axiom.dll', 'axiom_example.exe'):
        raise ValueError('Unexpected Windows signing input')
    if not windows_signing_required(role):
        return False
    e = os.environ
    pin = e.get('WINDOWS_SIGNER_SHA256', '')
    if not re.fullmatch('[a-fA-F0-9]{64}', pin):
        raise ValueError('Missing qualified Windows signer')
    system = Path(e['SystemRoot'])
    exe = system / 'System32/WindowsPowerShell/v1.0/powershell.exe'
    script = r"""
$ErrorActionPreference = 'Stop'
$hash = [Security.Cryptography.SHA256]::Create()
$cert = @(Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert | Where-Object {
    $_.HasPrivateKey -and [BitConverter]::ToString($hash.ComputeHash($_.RawData)).Replace('-', '') -ieq $env:PIN
})
if ($cert.Count -ne 1) { throw 'Expected one qualified signing certificate' }
$result = Set-AuthenticodeSignature -FilePath $env:PAYLOAD -Certificate $cert[0] -HashAlgorithm SHA256
if ($result.Status -ne 'Valid') { throw 'Signing failed' }
"""
    subprocess.run([str(exe), '-NoProfile', '-NonInteractive', '-Command', script], check=True,
                   env={**{k:e[k] for k in ('SystemRoot','TEMP','TMP','USERPROFILE','APPDATA','LOCALAPPDATA')},
                        'PIN':pin, 'PAYLOAD':str(path.resolve())})
    return True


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
    if role not in WINDOWS_HOSTS:
        return
    signed = not os.getenv('AXIOM_RECIPIENT') or windows_signing_required(role)

    def check(payload, suffix):
        if signed:
            verify_authenticode(payload, suffix)
        elif hashlib.file_digest(payload, 'sha256').digest() == hashlib.sha256().digest():
            raise ValueError('Empty Windows payload')

    if role == 'winrn':
        path, = files.values()
        with tarfile.open(path, 'r:gz') as archive:
            with archive.extractfile('package/native/windows/bin/axiom.dll') as payload:
                check(payload, '.dll')
    elif role == 'windows':
        for name, members in [('axiom-sdk-windows.zip', ['bin/axiom.dll']),
                              ('axiom-demo-windows.zip', ['axiom.dll', 'axiom_example.exe'])]:
            with zipfile.ZipFile(files[name]) as archive:
                for member in members:
                    if archive.namelist().count(member) != 1:
                        raise ValueError('Expected one Windows payload')
                    with archive.open(member) as payload:
                        check(payload, Path(member).suffix)
    return 'verified' if signed else 'not-performed'


def record(role):
    if role not in delivery_roles():
        raise ValueError('Unrequested producer')
    build = read_identity(REPO)
    revision = os.environ['GITHUB_SHA']
    if role == 'windows':
        directory = Path(os.environ['ROOT'])/'packages'
    elif role == 'web':
        directory = Path('out/preview-assets')
        package_fonts(REPO, directory, revision)
    else:
        directory = Path('out/native-release-assets')
    files = {path.name: path for path in directory.glob('*.zip')}
    if role == 'web' and (directory/MCP_ARCHIVE).exists():
        files[MCP_ARCHIVE] = directory/MCP_ARCHIVE
    if set(files) != delivery_roles()[role]:
        raise ValueError(f'Unexpected {role} file set')
    digests = {name: sha256(path) for name, path in files.items()}
    if role == 'windows':
        proof = json.loads(Path(os.environ['WINDOWS_PROOF']).read_text(encoding='utf-8'))
        if proof != dict(revision=revision, version=build['displayVersion'],
                         run=os.environ['GITHUB_RUN_ID'], digests=digests):
            raise ValueError('Windows consumer proof does not match delivery')
    for filename, name in rn_names(role, build).items():
        path = Path('out/rn-tarballs')/filename
        check_tarball(path, name, revision, build)
        files[filename] = path
        digests[filename] = sha256(path)
    if os.getenv('PORTABLE') == 'true' and os.getenv('DELIVER') == 'true':
        signing = verify_windows_payloads(role, files)
    else:
        signing = None
    with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as summary:
        if signing == 'not-performed':
            print(f'- {role} Authenticode signing and verification were not performed.', file=summary)
        for filename, path in sorted(files.items()):
            if os.environ.get('DELIVER') == 'true':
                save(path, digests[filename])
            print(f'- {filename} SHA256 `{digests[filename]}`', file=summary)
            print(f'::notice::Verified {filename} SHA256 {digests[filename]}')
    receipt = dict(identity(), role=role, digests=digests)
    if os.getenv('AXIOM_RECIPIENT'):
        from tools.release import candidate
        receipt.update(contract=candidate.contract(role), graphs=candidate.inspect(role))
    if signing:
        receipt['authenticode'] = signing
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
    roles = delivery_roles()
    if receipts.keys() != roles.keys():
        raise ValueError('Incomplete build')
    for role, data in receipts.items():
        if data['role'] != role or any(data[k] != v for k, v in expected.items()):
            raise ValueError('Receipt belongs to a different run, revision or build')
        if (set(data['digests']) != delivery_roles()[role] | rn_names(role, build).keys()
                or not all(re.fullmatch('[0-9a-f]{64}', d) for d in data['digests'].values())):
            raise ValueError('Incomplete or invalid package receipt')
        if os.getenv('AXIOM_RECIPIENT') and role in WINDOWS_HOSTS:
            status = 'not-performed' if os.environ['GITHUB_REF'] == unsigned_windows_tag() else 'verified'
            if data.get('authenticode') != status:
                raise ValueError('Unexpected Authenticode receipt')
        files.update(data['digests'])
    if os.getenv('AXIOM_RECIPIENT'):
        from tools.release import exchange
        ids = json.loads(os.environ['ARTIFACTS'])
        if 'winrn' not in roles and ids.get('winrn') == '':
            del ids['winrn']
        if ids.keys() != roles.keys():
            raise ValueError('Missing encrypted producer')
        exchange.restore({r: (data['digests'], ids[r]) for r, data in receipts.items()}, stage_path())
    restore(files, output)
    verify_release(output, expected['revision'], build)
    for role in RN:
        for name, package in rn_names(role, build).items():
            check_tarball(output/name, package, expected['revision'], build)
    for name in ('SHA256SUMS', 'release.json'):
        files[name] = sha256(output/name)
        if os.getenv('AXIOM_RECIPIENT'):
            continue
        if os.getenv('PORTABLE') == 'true':
            from tools.release.portable_delivery import current
            current('PUT', output/name, 'delivery')
        else:
            save(output/name, files[name])
    if os.getenv('AXIOM_RECIPIENT'):
        metadata = {n: files[n] for n in ('SHA256SUMS','release.json')}
        exchange.seal('metadata', metadata, output)
        return dict(artifacts=ids, files=files)
    return files


def unpack_delivery(payload, output):
    if 'artifacts' not in payload:
        if os.getenv('METADATA'):
            raise ValueError('Missing encrypted delivery')
        return restore(payload, output)
    from tools.release import exchange
    files, ids = payload['files'], payload['artifacts']
    entries = {}
    for role, fixed in delivery_roles().items():
        names = fixed | rn_names(role, read_identity(REPO)).keys()
        entries[role] = ({n: files[n] for n in names}, ids[role])
    entries['metadata'] = ({n: files[n] for n in ('SHA256SUMS', 'release.json')}, os.environ['METADATA'])
    if set(files) != {n for group, _ in entries.values() for n in group} or ids.keys() != delivery_roles().keys():
        raise ValueError('Unexpected encrypted delivery')
    exchange.restore(entries, stage_path())
    restore(files, output)


def restore(files, output):
    output.mkdir(parents=True)
    for name, digest in files.items():
        if not re.fullmatch('[a-zA-Z0-9_.-]+', name) or name.startswith('.'):
            raise ValueError('Unexpected delivery filename')
        source = stage_path()/name
        if os.getenv('PORTABLE') == 'true' and not (os.getenv('AXIOM_RECIPIENT') or os.getenv('METADATA')):
            from tools.release.portable_delivery import current
            current('GET', source, 'delivery', digest)
        if source.is_symlink() or not source.is_file():
            raise ValueError('Missing delivery file')
        with source.open('rb') as src, (output/name).open('xb') as dst:
            shutil.copyfileobj(src, dst)
        if sha256(output/name) != digest:
            raise ValueError(f'Changed delivery file {name}')


def verify_draft(draft, directory, tag):
    public = {name for entries in ROLES.values() for name in entries if name.endswith('.zip')}
    public.update(('SHA256SUMS', 'release.json'))
    assets = draft['assets']
    if (draft['draft'] is not True or draft['tag_name'] != tag or len(assets) != 11
            or {item['name'] for item in assets} != public):
        raise ValueError('Unexpected draft contents')
    for item in assets:
        path = directory / item['name']
        if (item['state'] != 'uploaded' or item['size'] != path.stat().st_size
                or item['digest'] != 'sha256:' + sha256(path)):
            raise ValueError('Release asset mismatch')


if __name__ == '__main__':
    if sys.argv[1] == 'verify-draft':
        tag = os.environ['GITHUB_REF_NAME']
        releases = json.loads(subprocess.check_output(['gh', 'api', '--paginate', '--slurp',
                              'repos/Mostorm-Labs/axiom/releases?per_page=100']))
        draft, = [r for page in releases for r in page if r['tag_name'] == tag]
        verify_draft(draft, Path(sys.argv[2]), tag)
    elif sys.argv[1] == 'collect':
        if os.getenv('AXIOM_RECIPIENT') and (os.environ['INCLUDE_MCP'] != str(include_mcp()).lower()
                or os.environ['INCLUDE_RN'] != str(include_rn()).lower()
                or (not include_rn() and os.getenv('WINRN_RECEIPT'))):
            raise ValueError('Signed SDK delivery scope mismatch')
        result = combine({role: json.loads(os.environ[role.upper()+'_RECEIPT']) for role in delivery_roles()},
                         Path('out/verified'))
        print(f"::notice::Verified 9 release ZIPs, {5 if include_rn() else 0} RN packages and {int(include_mcp())} MCP packages for {identity()}")
        with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as f:
            print('files='+json.dumps(result, separators=(',', ':')), file=f)
    elif sys.argv[1] == 'upload':
        from tools.release.portable_delivery import current
        receipt = json.loads(os.environ['RECEIPT'])
        role = receipt['role']
        if (any(receipt[k] != v for k, v in identity().items())
                or set(receipt['digests']) != delivery_roles()[role] | rn_names(role, read_identity(REPO)).keys()):
            raise ValueError('Unexpected upload receipt')
        if os.getenv('AXIOM_RECIPIENT'):
            from tools.release import exchange
            exchange.seal(role, receipt['digests'], stage_path())
            sys.exit(0)
        for name, digest in receipt['digests'].items():
            path = stage_path()/name
            if path.is_symlink() or sha256(path) != digest:
                raise ValueError('Package changed before upload')
            current('PUT', path, 'delivery')
    elif sys.argv[1] == 'restore':
        unpack_delivery(json.loads(os.environ['DELIVERY_FILES']), Path(sys.argv[2]))
    else:
        record(sys.argv[1])
