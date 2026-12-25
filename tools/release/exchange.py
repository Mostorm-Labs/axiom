"""One encrypted Actions artifact per role. Only the verified digest map crosses jobs."""
import hashlib
import http.client
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tarfile
import tempfile
from urllib.parse import urlsplit
import zipfile

REPO = 'Mostorm-Labs/axiom'
API = '/repos/' + REPO + '/actions/artifacts/'
LIMIT = 2 * 1024**3
# github.com/FiloSottile/age/releases/tag/v1.4.0. No PATH lookups or plugins.
AGE = {
    ('Darwin', 'arm64'): ('darwin-arm64.tar.gz', '4df1e454ac5385da12332df159e74c1c834cd59aac80dc084d0dcac3a9ce4876'),
    ('Windows', 'amd64'): ('windows-amd64.zip', '127128b0b996b289f83515cf623665c720260cbfbb3546fbf5954e5f50b7b45f'),
}


def require(ok):
    if not ok:
        raise ValueError('Invalid encrypted release handoff')


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def request(host, path, dest=None, token=None):
    """Never forward API credentials. A second redirect is an error."""
    conn = http.client.HTTPSConnection(host, timeout=240)
    try:
        headers = {'Authorization': 'Bearer ' + token} if token else {}
        conn.request('GET', path, headers={'User-Agent': 'axiom-delivery', **headers})
        response = conn.getresponse()
        if dest is None:
            require(response.status == 200)
            return json.loads(response.read(64 * 1024))
        if response.status == 302:
            location = response.getheader('Location')
            require(location)
            return location
        require(response.status == 200)
        with dest.open('xb') as out:
            while chunk := response.read(1024 * 1024):
                require(out.tell() + len(chunk) <= LIMIT)
                out.write(chunk)
    except Exception:
        raise ValueError('Release download failed') from None
    finally:
        conn.close()


def download(host, path, dest, token=None):
    location = request(host, path, dest, token)
    if location is not None:
        u = urlsplit(location)
        require(u.scheme == 'https' and u.hostname and u.netloc == u.hostname and u.query
                and re.search(r'(?:^|&)(?:sig|X-Amz-Signature)=[^&]+', u.query)
                and not u.fragment and u.path.startswith('/') and not u.path.startswith('//')
                and (u.hostname == 'release-assets.githubusercontent.com' if host == 'github.com'
                     else re.fullmatch(r'productionresults[a-z0-9]+\.blob\.core\.windows\.net|results-receiver\.actions\.githubusercontent\.com', u.hostname)))
        require(request(u.hostname, u.path + '?' + u.query, dest) is None)


def install(folder):
    suffix, checksum = AGE[platform.system(), platform.machine().lower()]
    archive = folder / suffix
    download('github.com', '/FiloSottile/age/releases/download/v1.4.0/age-v1.4.0-' + suffix, archive)
    require(digest(archive) == checksum)
    binary = folder / ('age.exe' if suffix.endswith('.zip') else 'age')
    with binary.open('xb') as target:
        if suffix.endswith('.zip'):
            with zipfile.ZipFile(archive) as z:
                target.write(z.read('age/age.exe'))
                with (folder / 'age-keygen.exe').open('xb') as keygen:
                    keygen.write(z.read('age/age-keygen.exe'))
        else:
            with tarfile.open(archive) as z:
                with z.extractfile('age/age') as stream:
                    shutil.copyfileobj(stream, target)
                generator = folder / 'age-keygen'
                with z.extractfile('age/age-keygen') as stream, generator.open('xb') as keygen:
                    shutil.copyfileobj(stream, keygen)
                generator.chmod(0o700)
    binary.chmod(0o700)
    return binary


def identity_line():
    secret = os.environ['AXIOM_SEALED_IDENTITY'].strip()
    require(re.fullmatch(r'AGE-SECRET-KEY-1[A-Z0-9]{58}', secret))
    return (secret + '\n').encode('ascii')


def public_recipient(binary):
    generator = binary.with_name('age-keygen' + binary.suffix)
    public = subprocess.check_output([generator, '-y'], input=identity_line(),
                                     stderr=subprocess.DEVNULL, timeout=15,
                                     env={k: os.environ[k] for k in ('SystemRoot', 'TEMP', 'TMP') if k in os.environ})
    require(re.fullmatch(b'age1[a-z0-9]{58}', public.strip()))
    return public.strip().decode('ascii')


def verify_recipient(binary):
    # Both isolated environments must match the recipient in the signed receipt.
    expected = os.environ['AXIOM_EXPECTED_RECIPIENT']
    require(re.fullmatch(r'age1[a-z0-9]{58}', expected))
    require(public_recipient(binary) == expected)


def transform(binary, source, dest, recipient=None):
    if recipient:
        require(re.fullmatch(r'age1[a-z0-9]{58}', recipient))
        args, key = ['-r', recipient], b''
    else:
        args, key = ['-d', '-i', '-'], identity_line()
    safe = {k: os.environ[k] for k in ('SystemRoot', 'TEMP', 'TMP') if k in os.environ}
    with dest.open('xb') as stream:
        subprocess.run([binary, *args, source], input=key, stdout=stream, env=safe,
                       stderr=subprocess.DEVNULL, check=True, timeout=300)


def binding(role, files):
    e = os.environ
    run, sha, tag = e['GITHUB_RUN_ID'], e['GITHUB_SHA'], e['GITHUB_REF']
    require(e['GITHUB_REPOSITORY_ID'] == '1306396623' and e['GITHUB_REPOSITORY'] == REPO
            and e['GITHUB_RUN_ATTEMPT'] == '1' and e['GITHUB_REF_PROTECTED'] == 'true'
            and e['GITHUB_EVENT_NAME'] == 'push' and re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+', tag)
            and e['GITHUB_WORKFLOW_REF'] == REPO + '/.github/workflows/sdk-preview-release.yml@' + tag
            and re.fullmatch('[1-9][0-9]*', run) and re.fullmatch('[0-9a-f]{40}', sha)
            and re.fullmatch('[1-9][0-9]*', e['GITHUB_RUN_NUMBER'])
            and role in ('protocol', 'web', 'windows', 'winrn', 'apple', 'metadata', 'desktop')
            and files and all(re.fullmatch('[a-zA-Z0-9][a-zA-Z0-9_.-]*', n)
                              and re.fullmatch('[0-9a-f]{64}', d) for n, d in files.items()))
    return dict(repository=1306396623, run=run, tag=tag, attempt=1, sha=sha,
                build=e['GITHUB_RUN_NUMBER'], role=role, digests=files)


def desktop_tag():
    from tools.release.local_delivery import unsigned_windows_tag
    return unsigned_windows_tag()


def seal(role, files, directory):
    context = binding(role, files)
    if role == 'desktop':
        require(os.environ['RUNNER_ENVIRONMENT'] == 'github-hosted' and os.environ['RUNNER_OS'] == 'Windows'
                and os.environ['GITHUB_JOB'] == 'build-windows' and set(files) == {'request.zip'}
                and context['tag'] == desktop_tag())
    root = Path(os.environ['RUNNER_TEMP']) / ('sealed-' + context['run'])
    root.mkdir(mode=0o700)
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        tmp = Path(tmp)
        packet = tmp / 'payload.tar'
        (tmp / 'binding.json').write_text(json.dumps(context, sort_keys=True))
        with tarfile.open(packet, 'x') as tar:
            tar.add(tmp / 'binding.json', 'binding.json')
            for name, expected in sorted(files.items()):
                path = directory / name
                require(path.is_file() and not path.is_symlink() and digest(path) == expected)
                tar.add(path, name, recursive=False)
        require(packet.stat().st_size < LIMIT - 1024**2)
        require(os.environ['AXIOM_RECIPIENT'])
        transform(install(tmp), packet, root / 'sealed.age', os.environ['AXIOM_RECIPIENT'])


def fetch(context, receipt, dest):
    artifact_id, checksum = receipt.split(':')
    require(re.fullmatch('[1-9][0-9]*', artifact_id) and re.fullmatch('[0-9a-f]{64}', checksum))
    path = API + artifact_id
    token = os.environ['GH_TOKEN']
    require(token)
    meta = request('api.github.com', path, token=token)
    run = meta['workflow_run']
    require(meta['id'] == int(artifact_id) and meta['expired'] is False
            and meta['name'] == f"axiom-{context['run']}-1-{context['role']}"
            and meta['digest'] == 'sha256:' + checksum and 0 < meta['size_in_bytes'] <= LIMIT
            and run['id'] == int(context['run']) and run['repository_id'] == run['head_repository_id'] == 1306396623
            and run['head_sha'] == context['sha'])
    download('api.github.com', path + '/zip', dest, token)
    require(digest(dest) == checksum)


def restore(entries, directory):
    e = os.environ
    if 'desktop' in entries:
        require(set(entries) == {'desktop'} and set(entries['desktop'][0]) == {'request.zip'}
                and e['RUNNER_ENVIRONMENT'] == 'self-hosted' and e['RUNNER_NAME'] == 'windows-ci-02'
                and e['RUNNER_OS'] == 'Windows' and e['RUNNER_ARCH'] == 'X64'
                and e['GITHUB_JOB'] == 'desktop-accept' and e['GITHUB_REF'] == desktop_tag()
                and e['AXIOM_EXPECTED_RECIPIENT'] != e['RELEASE_RECIPIENT'])
    else:
        require(e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'macOS')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        binary = install(tmp)
        verify_recipient(binary)
        for role, (files, receipt) in entries.items():
            context = binding(role, files)
            archive, cipher, packet = (tmp / (role + ext) for ext in ('.zip', '.age', '.tar'))
            fetch(context, receipt, archive)
            with zipfile.ZipFile(archive) as z:
                require(z.namelist() == ['sealed.age'] and z.infolist()[0].file_size <= LIMIT)
                with z.open('sealed.age') as src, cipher.open('xb') as dst:
                    shutil.copyfileobj(src, dst)
            transform(binary, cipher, packet)
            with tarfile.open(packet, 'r:') as tar:
                require(tar.getnames() == ['binding.json', *sorted(files)]
                        and all(m.isfile() for m in tar) and tar.getmember('binding.json').size <= 16384)
                require(json.load(tar.extractfile('binding.json')) == context)
                for name, expected in files.items():
                    with tar.extractfile(name) as src, (directory / name).open('xb') as dst:
                        shutil.copyfileobj(src, dst)
                    require(digest(directory / name) == expected)
            for path in (archive, cipher, packet):
                path.unlink()


if __name__ == '__main__':
    import sys
    action, directory, *args = sys.argv[1:]
    directory = Path(directory)
    if action == 'seal':
        seal('protocol', {'candidate.tgz': digest(directory / 'candidate.tgz')}, directory)
    elif action == 'restore':
        expected, receipt = args
        restore({'protocol': ({'candidate.tgz': expected}, receipt)}, directory)
    else:
        raise ValueError('Unexpected exchange command')
