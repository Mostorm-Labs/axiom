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
from tools.release.windows_source import release
from tools.release.apple_source import manual as apple_manual, release as apple_release
from tools.release.mcp_package import ARCHIVE as MCP_ARCHIVE
from tools.release.version_identity import manifest_identity, read_identity

REPO = Path(__file__).resolve().parents[2]
ROLES = {
    'windows': {'axiom-sdk-windows.zip', 'axiom-demo-windows.zip'},
    'web': {MCP_ARCHIVE, 'axiom-sdk-js.zip', 'axiom-demo-web.zip', 'axiom-font-assets.zip'},
    'apple': {'axiom-sdk-ios.zip', 'axiom-sdk-macos.zip', 'axiom-sdk-android-arm64-v8a.zip',
              'axiom-sdk-android-x86_64.zip'},
}
def include_mcp():
    return 'mcp' in release_plan(REPO)


def delivery_roles():
    roles = {name: files.copy() for name, files in ROLES.items()}
    if not include_mcp():
        roles['web'].remove(MCP_ARCHIVE)
    return roles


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
    if portable and os.getenv('RUNNER_ENVIRONMENT') != 'github-hosted' and not (release(os.environ) or apple_release(os.environ) or apple_manual(os.environ)):
        raise ValueError('Unexpected portable transfer host')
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


WINDOWS_HOSTS = {'windows': 'windows-ci-02'}


def windows_signing_required(role):
    """Legacy CI-02 helper only. CI-01 signs through the desktop pair gate."""
    e = os.environ
    if (role not in WINDOWS_HOSTS
            or e.get('RUNNER_OS') != 'Windows' or e.get('RUNNER_ARCH') != 'X64'
            or e.get('GITHUB_REPOSITORY_ID') != '1306396623' or e.get('GITHUB_EVENT_NAME') != 'push'
            or e.get('GITHUB_REF_PROTECTED') != 'true' or e.get('GITHUB_RUN_ATTEMPT') != '1'
            or not re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+', e.get('GITHUB_REF', ''))
            or e.get('GITHUB_WORKFLOW_REF') != 'Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@' + e['GITHUB_REF']
            or e.get('AXIOM_BUILD_NUMBER') != e['GITHUB_RUN_NUMBER']):
        raise ValueError('Unqualified signing request')
    if e.get('RUNNER_ENVIRONMENT') != 'self-hosted' or e.get('RUNNER_NAME') != WINDOWS_HOSTS[role]:
        raise ValueError('Unqualified signing host')
    return True


def sign_windows(role, path):
    """Return whether this release applied Authenticode, preserving existing bytes otherwise."""
    if not path.is_file() or path.is_symlink() or path.name not in ('axiom.dll', 'axiom_example.exe'):
        raise ValueError('Unexpected Windows signing input')
    windows_signing_required(role)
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
    if os.getenv('AXIOM_RECIPIENT') and (not release(os.environ)
            or os.environ['AXIOM_RECIPIENT'] != os.environ['WINDOWS_RECIPIENT']):
        raise ValueError('Unqualified Windows delivery')

    if role == 'windows':
        for name, members in [('axiom-sdk-windows.zip', ['bin/axiom.dll']),
                              ('axiom-demo-windows.zip', ['axiom.dll', 'axiom_example.exe'])]:
            with zipfile.ZipFile(files[name]) as archive:
                for member in members:
                    if archive.namelist().count(member) != 1:
                        raise ValueError('Expected one Windows payload')
                    with archive.open(member) as payload:
                        verify_authenticode(payload, Path(member).suffix)
    return 'verified'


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
        if os.getenv('GITHUB_JOB') == 'build-windows':
            if (not release(os.environ) or not os.getenv('AXIOM_RECIPIENT')
                    or json.loads(Path('out/b/signed-digests.json').read_text()) != digests):
                raise ValueError('Delivery differs from the signed desktop batch')
    if os.getenv('PORTABLE') == 'true' and os.getenv('DELIVER') == 'true':
        signing = verify_windows_payloads(role, files)
    else:
        signing = None
    with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as summary:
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
        if (set(data['digests']) != delivery_roles()[role]
                or not all(re.fullmatch('[0-9a-f]{64}', d) for d in data['digests'].values())):
            raise ValueError('Incomplete or invalid package receipt')
        if role == 'windows' and data.get('authenticode') != 'verified':
            raise ValueError('Unexpected Authenticode receipt')
        files.update(data['digests'])
    if os.getenv('AXIOM_RECIPIENT'):
        from tools.release import exchange
        ids = json.loads(os.environ['ARTIFACTS'])
        if ids.keys() != roles.keys():
            raise ValueError('Missing encrypted producer')
        exchange.restore({r: (data['digests'], ids[r]) for r, data in receipts.items()}, stage_path())
    restore(files, output)
    verify_release(output, expected['revision'], build)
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
        names = fixed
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


def relay():
    from tools.release import candidate, exchange
    from tools.release.portable_delivery import current
    e = os.environ
    item = json.loads(e['WINDOWS_RECEIPT'])
    files = item['digests']
    if (e['GITHUB_EVENT_NAME'] != 'workflow_dispatch' or e['GITHUB_JOB'] != 'windows-relay'
            or e['GITHUB_REF'] != 'refs/tags/v' + read_identity(REPO)['version']
            or e['GITHUB_RUN_NUMBER'] != e['AXIOM_BUILD_NUMBER']
            or any(item[k] != v for k, v in identity().items())
            or item['role'] != 'windows' or item['authenticode'] != 'verified'
            or item['contract'] != candidate.contract('windows') or set(files) != ROLES['windows']
            or set(item['graphs']) != {'windows'} or not re.fullmatch('[a-f0-9]{64}', item['graphs']['windows'])):
        raise ValueError('Wrong manual Windows receipt')
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        exchange.restore({'windows': (files, e['WINDOWS_PACKET'])}, folder)
        for name in sorted(files):
            current('PUT', folder/name, 'delivery')


def stage_manual(receipt):
    e = os.environ
    role = receipt.get('role')
    files = receipt.get('digests', {})
    run, sha, ref, build = e['GITHUB_RUN_ID'], e['GITHUB_SHA'], e['GITHUB_REF'], e['GITHUB_RUN_NUMBER']
    if (role != 'apple' or e.get('GITHUB_EVENT_NAME') != 'workflow_dispatch'
            or e.get('GITHUB_REPOSITORY_ID') != '1306396623' or e.get('GITHUB_REPOSITORY') != 'Mostorm-Labs/axiom'
            or e.get('GITHUB_RUN_ATTEMPT') != '1' or e.get('PORTABLE') != 'true' or e.get('DELIVER') != 'true'
            or e.get('AXIOM_RECIPIENT') or e.get('AXIOM_STORE_TOKEN')
            or e.get('AXIOM_BUILD_NUMBER') != build
            or any(receipt.get(k) != v for k, v in identity().items())
            or set(files) != ROLES['apple']
            or not all(re.fullmatch('[0-9a-f]{64}', d) for d in files.values())):
        raise ValueError('Unexpected manual Apple staging context')
    tree = subprocess.check_output(['git', 'rev-parse', 'HEAD^{tree}'], cwd=REPO, text=True).strip()
    if not re.fullmatch('[0-9a-f]{40}', tree):
        raise ValueError('Invalid manual Apple tree')
    expected_tree = e.get('AXIOM_NATIVE_TREE')
    if expected_tree and tree != expected_tree:
        raise ValueError('Manual Apple tree mismatch')
    context = dict(repository=1306396623, run=run, attempt=1, ref=ref, sha=sha, tree=tree,
                   build=build, role='apple', digests=files)
    root = Path(e['RUNNER_TEMP']) / ('sealed-' + run)
    root.mkdir(mode=0o700)
    packet = root / 'manual-apple.tar'
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        binding = Path(tmp) / 'binding.json'
        binding.write_text(json.dumps(context, sort_keys=True))
        with tarfile.open(packet, 'x') as tar:
            tar.add(binding, 'binding.json')
            for name, expected in sorted(files.items()):
                path = stage_path() / name
                if path.is_symlink() or not path.is_file() or sha256(path) != expected:
                    raise ValueError('Package changed before manual staging')
                tar.add(path, name, recursive=False)
    from tools.release import exchange
    if packet.stat().st_size >= exchange.LIMIT - 1024**2:
        packet.unlink()
        raise ValueError('Oversize manual Apple packet')


def verify_manual_apple_job(run, sha, target, token):
    from tools.release import exchange
    page = exchange.request('api.github.com',
                            f'/repos/{exchange.REPO}/actions/runs/{run}/attempts/1/jobs?per_page=100',
                            token=token)
    jobs = page.get('jobs', [])
    if page.get('total_count') != len(jobs):
        raise ValueError('Truncated manual Apple job inventory')
    matches = [j for j in jobs if j.get('name') == 'sdk / native-sdk / native (apple)']
    if len(matches) != 1:
        raise ValueError('Missing or ambiguous manual Apple producer job')
    job = matches[0]
    if (job.get('run_id') != int(run) or job.get('run_attempt') != 1
            or job.get('head_sha') != sha or job.get('status') != 'completed'
            or job.get('conclusion') != 'success'):
        raise ValueError('Unverified manual Apple producer job')
    labels = set(job.get('labels') or [])
    group_name = str(job.get('runner_group_name') or '').lower()
    if target == 'hosted':
        if labels != {'macos-15'} or group_name != 'github actions':
            raise ValueError('Unexpected hosted Apple producer runner')
        return
    hosts = {'02': (490, 'mac-ci-arm64-02', 'axiom-delivery-490'),
             '03': (666, 'mac-ci-arm64-03-Gin', 'mac-ci-arm64-03')}
    base_labels = {'self-hosted', 'macOS', 'ARM64'}
    if target in hosts:
        rid, rname, pin = hosts[target]
        ok = (job.get('runner_id') == rid and job.get('runner_name') == rname
              and job.get('runner_group_id') == 1 and group_name == 'default'
              and labels == base_labels | {pin})
    elif target == 'pool':
        ok = ((job.get('runner_id'), job.get('runner_name')) in {(490, 'mac-ci-arm64-02'), (666, 'mac-ci-arm64-03-Gin')}
              and job.get('runner_group_id') == 1 and group_name == 'default'
              and labels == base_labels)
    else:
        ok = False
    if not ok:
        raise ValueError('Unexpected local Apple producer runner')


def relay_apple():
    from tools.release import exchange
    from tools.release.portable_delivery import current
    e = os.environ
    run, sha, ref, build = e['GITHUB_RUN_ID'], e['GITHUB_SHA'], e['GITHUB_REF'], e['GITHUB_RUN_NUMBER']
    target = e.get('APPLE_TARGET', '')
    expected_tree = e.get('EXPECTED_TREE', '')
    version = read_identity(REPO)['version']
    item = json.loads(e['APPLE_RECEIPT'])
    files = item.get('digests', {})
    if (e.get('RUNNER_ENVIRONMENT') != 'github-hosted' or e.get('RUNNER_OS') != 'Linux'
            or e.get('RUNNER_ARCH') != 'X64' or e.get('GITHUB_EVENT_NAME') != 'workflow_dispatch'
            or e.get('GITHUB_JOB') != 'verify-release' or e.get('GITHUB_REPOSITORY_ID') != '1306396623'
            or e.get('GITHUB_REPOSITORY') != exchange.REPO or e.get('GITHUB_RUN_ATTEMPT') != '1'
            or e.get('AXIOM_BUILD_NUMBER') != build
            or e.get('GITHUB_WORKFLOW_REF') != exchange.REPO + '/.github/workflows/sdk-preview-release.yml@' + ref
            or target not in ('hosted', 'pool', '02', '03')
            or (ref.startswith('refs/tags/') and ref != 'refs/tags/v' + version)
            or (target != 'hosted' and (e.get('GITHUB_REF_PROTECTED') != 'true'
                                        or ref not in ('refs/heads/main', 'refs/tags/v' + version)
                                        or not re.fullmatch('[0-9a-f]{40}', expected_tree)))
            or any(item.get(k) != v for k, v in identity().items())
            or item.get('role') != 'apple' or set(files) != ROLES['apple']
            or not all(re.fullmatch('[0-9a-f]{64}', d) for d in files.values())):
        raise ValueError('Wrong manual Apple receipt')
    packet = e.get('APPLE_PACKET', '')
    parts = packet.split(':')
    if len(parts) != 2 or not re.fullmatch('[1-9][0-9]*', parts[0]) or not re.fullmatch('[0-9a-f]{64}', parts[1]):
        raise ValueError('Invalid manual Apple packet reference')
    artifact_id, checksum = parts
    token = e.get('GH_TOKEN', '')
    if not token:
        raise ValueError('Missing read token for manual Apple relay')
    verify_manual_apple_job(run, sha, target, token)
    meta = exchange.request('api.github.com', exchange.API + artifact_id, token=token)
    workflow_run = meta.get('workflow_run', {})
    if (meta.get('id') != int(artifact_id) or meta.get('expired') is not False
            or meta.get('name') != f'axiom-manual-{run}-1-apple'
            or meta.get('digest') != 'sha256:' + checksum
            or not 0 < meta.get('size_in_bytes', 0) <= exchange.LIMIT
            or workflow_run.get('id') != int(run)
            or workflow_run.get('repository_id') != 1306396623
            or workflow_run.get('head_repository_id') != 1306396623
            or workflow_run.get('head_sha') != sha):
        raise ValueError('Invalid manual Apple artifact metadata')
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        archive, tar_path, folder = root / 'apple.zip', root / 'manual-apple.tar', root / 'files'
        folder.mkdir(mode=0o700)
        exchange.download('api.github.com', exchange.API + artifact_id + '/zip', archive, token)
        if sha256(archive) != checksum:
            raise ValueError('Corrupt manual Apple artifact archive')
        with zipfile.ZipFile(archive) as z:
            if z.namelist() != ['manual-apple.tar'] or z.infolist()[0].file_size > exchange.LIMIT:
                raise ValueError('Unexpected manual Apple archive contents')
            with z.open('manual-apple.tar') as src, tar_path.open('xb') as dst:
                shutil.copyfileobj(src, dst)
        with tarfile.open(tar_path, 'r:') as tar:
            members = tar.getmembers()
            if (tar.getnames() != ['binding.json', *sorted(files)]
                    or not all(m.isfile() for m in members)
                    or tar.getmember('binding.json').size > 16384):
                raise ValueError('Unexpected manual Apple packet layout')
            binding = json.load(tar.extractfile('binding.json'))
            tree = expected_tree or binding.get('tree', '')
            expected_binding = dict(repository=1306396623, run=run, attempt=1, ref=ref, sha=sha,
                                    tree=tree, build=build, role='apple', digests=files)
            if not re.fullmatch('[0-9a-f]{40}', tree) or binding != expected_binding:
                raise ValueError('Manual Apple binding mismatch')
            for name, expected in sorted(files.items()):
                dest = folder / name
                with tar.extractfile(name) as src, dest.open('xb') as dst:
                    shutil.copyfileobj(src, dst)
                if sha256(dest) != expected:
                    raise ValueError('Manual Apple archive digest mismatch: ' + name)
                with zipfile.ZipFile(dest) as check_zip:
                    if check_zip.testzip() is not None:
                        raise ValueError('Corrupt manual Apple ZIP: ' + name)
        for name in sorted(files):
            current('PUT', folder / name, 'delivery')


if __name__ == '__main__':
    if sys.argv[1] == 'verify-draft':
        tag = os.environ['GITHUB_REF_NAME']
        releases = json.loads(subprocess.check_output(['gh', 'api', '--paginate', '--slurp',
                              'repos/Mostorm-Labs/axiom/releases?per_page=100']))
        draft, = [r for page in releases for r in page if r['tag_name'] == tag]
        verify_draft(draft, Path(sys.argv[2]), tag)
    elif sys.argv[1] == 'relay':
        relay()
    elif sys.argv[1] == 'relay-apple':
        relay_apple()
    elif sys.argv[1] == 'stage-manual':
        stage_manual(json.loads(os.environ['RECEIPT']))
    elif sys.argv[1] == 'collect':
        if os.getenv('AXIOM_RECIPIENT') and (os.environ['INCLUDE_MCP'] != str(include_mcp()).lower()
                or os.getenv('WINRN_RECEIPT') or os.getenv('INCLUDE_RN')):
            raise ValueError('Signed SDK delivery scope mismatch')
        result = combine({role: json.loads(os.environ[role.upper()+'_RECEIPT']) for role in delivery_roles()},
                         Path('out/verified'))
        print(f"::notice::Verified 9 release ZIPs, {int(include_mcp())} MCP packages for {identity()}")
        with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as f:
            print('files='+json.dumps(result, separators=(',', ':')), file=f)
    elif sys.argv[1] == 'upload':
        from tools.release.portable_delivery import current
        receipt = json.loads(os.environ['RECEIPT'])
        role = receipt['role']
        if (any(receipt[k] != v for k, v in identity().items())
                or set(receipt['digests']) != delivery_roles()[role]):
            raise ValueError('Unexpected upload receipt')
        if os.getenv('AXIOM_RECIPIENT'):
            from tools.release import exchange
            exchange.seal(role, receipt['digests'], stage_path())
            sys.exit(0)
        if os.getenv('RUNNER_ENVIRONMENT') != 'github-hosted':
            raise ValueError('Private store upload requires a hosted runner')
        for name, digest in receipt['digests'].items():
            path = stage_path()/name
            if path.is_symlink() or sha256(path) != digest:
                raise ValueError('Package changed before upload')
            current('PUT', path, 'delivery')
    elif sys.argv[1] == 'restore':
        unpack_delivery(json.loads(os.environ['DELIVERY_FILES']), Path(sys.argv[2]))
    else:
        record(sys.argv[1])
