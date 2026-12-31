"""One receipt-bound artifact per role. Historical transfers retain the age format."""
from tools.release import candidate_refs
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile
from urllib.parse import urlsplit
import zipfile

from tools.release.age_tool import clean_env, install

REPO = 'Mostorm-Labs/axiom'
API = '/repos/' + REPO + '/actions/artifacts/'
LIMIT = 2 * 1024**3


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
    require(host == 'api.github.com')
    location = request(host, path, dest, token)
    if location is not None:
        u = urlsplit(location)
        require(u.scheme == 'https' and u.hostname and u.netloc == u.hostname and u.query
                and re.search(r'(?:^|&)(?:sig|X-Amz-Signature)=[^&]+', u.query)
                and not u.fragment and u.path.startswith('/') and not u.path.startswith('//')
                and re.fullmatch(r'productionresults[a-z0-9]+\.blob\.core\.windows\.net|results-receiver\.actions\.githubusercontent\.com', u.hostname))
        require(request(u.hostname, u.path + '?' + u.query, dest) is None)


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


def encrypt_windows(source, dest, recipient):
    """Run the pinned library without the producer's read-only API token."""
    import sys
    subprocess.run([sys.executable, '-I', '-B', Path(__file__).with_name('windows_age_library.py'),
                    source, dest, recipient], env=clean_env(), stdin=subprocess.DEVNULL,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True, timeout=300)


def check_handoff_proof(e, role):
    from tools.release import trusted_run
    try:
        event = trusted_run.event_from_environment(e)
        if (event['event'] == 'push' and event['attempt'] == 1 and e['GITHUB_REF_PROTECTED'] == 'true'
                and candidate_refs.full_ref(event['ref']) and '-rc.' in event['ref']
                and e['AXIOM_HANDOFF_PROOF'] == trusted_run.handoff_proof(event, role)):
            return True
    except (KeyError, ValueError, TypeError, OSError):
        pass
    raise ValueError('Release producer admission failed at handoff-proof')


def automatic_producer(e, role):
    """Recheck the read-only admitted producer before using a fixed recipient."""
    if (e.get('AXIOM_AUTO_PRODUCER') != 'true' or e.get('GITHUB_EVENT_NAME') not in ('push', 'workflow_dispatch')
            or {'web': 'build', 'protocol': 'protocol-candidate', 'windows': 'build-windows',
                'apple': 'native'}.get(role) != e.get('GITHUB_JOB')):
        return False
    if role in ('protocol', 'web') and '-rc.' in e.get('GITHUB_REF', ''):
        return check_handoff_proof(e, role)
    from tools.release import trusted_run
    from tools.release.github_read import GitHubRead
    try:
        event = trusted_run.event_from_environment(e)
        proof = trusted_run.admit(event, role, api=GitHubRead(e['GH_TOKEN']).api)
        return (isinstance(proof, dict)
                and all(type(proof.get(key)) is int for key in ('run', 'attempt', 'build'))
                and proof == dict(run=int(e['GITHUB_RUN_ID']), attempt=int(e['GITHUB_RUN_ATTEMPT']), sha=e['GITHUB_SHA'],
                                  ref=e['GITHUB_REF'], build=int(e['GITHUB_RUN_NUMBER'])))
    except (KeyError, ValueError, TypeError, OSError) as error:
        if '-rc.' in e.get('GITHUB_REF', ''):
            raise ValueError(trusted_run.safe_failure(error)) from None
        return False


def automatic_verifier(e):
    """Authenticate the isolated same-run verifier before decryption or resealing."""
    if (e.get('AXIOM_AUTO_VERIFY') != 'true' or e.get('GITHUB_EVENT_NAME') not in ('push', 'workflow_dispatch')
            or e.get('GITHUB_JOB') != 'verify-release'):
        return False
    if '-rc.' in e.get('GITHUB_REF', ''):
        return check_handoff_proof(e, 'verify')
    from tools.release import trusted_run
    from tools.release.github_read import GitHubRead
    try:
        event = trusted_run.event_from_environment(e)
        proof = trusted_run.admit(event, 'verify', api=GitHubRead(e['GH_TOKEN']).api)
        return (isinstance(proof, dict)
                and all(type(proof.get(key)) is int for key in ('run', 'attempt', 'build'))
                and proof == dict(run=int(e['GITHUB_RUN_ID']), attempt=int(e['GITHUB_RUN_ATTEMPT']), sha=e['GITHUB_SHA'],
                                  ref=e['GITHUB_REF'], build=int(e['GITHUB_RUN_NUMBER'])))
    except (KeyError, ValueError, TypeError, OSError):
        return False


def automatic_publisher(e):
    if (e.get('AXIOM_AUTO_PUBLISH') != 'true' or e.get('GITHUB_EVENT_NAME') not in ('push', 'workflow_dispatch')
            or e.get('GITHUB_JOB') != 'publish-auto'):
        return False
    from tools.release import trusted_run
    from tools.release.github_read import GitHubRead
    try:
        event = trusted_run.event_from_environment(e)
        proof = trusted_run.admit(event, 'publisher', api=GitHubRead(e['GH_TOKEN']).api)
        return (isinstance(proof, dict)
                and all(type(proof.get(key)) is int for key in ('run', 'attempt', 'build'))
                and proof == dict(run=int(e['GITHUB_RUN_ID']), attempt=int(e['GITHUB_RUN_ATTEMPT']), sha=e['GITHUB_SHA'],
                                  ref=e['GITHUB_REF'], build=int(e['GITHUB_RUN_NUMBER'])))
    except (KeyError, ValueError, TypeError, OSError):
        return False


def automatic_recovery(e):
    """Authenticate the live recovery job and return its original batch identity."""
    if (e.get('AXIOM_AUTO_RECOVERY') != 'true' or e.get('GITHUB_EVENT_NAME') not in ('push', 'workflow_dispatch')
            or e.get('GITHUB_JOB') != 'resume'):
        return None
    from tools.release import recovery_admission
    from tools.release.github_read import GitHubRead
    try:
        event = recovery_admission.event_from_environment(e)
        identity, _ = recovery_admission.collect(event, api=GitHubRead(e['GH_TOKEN']).api)
        return identity
    except (KeyError, ValueError, TypeError, OSError):
        return None


def binding(role, files):
    return _binding(role, files, automatic_recovery(os.environ))


def _binding(role, files, recovery):
    e = os.environ
    if recovery is not None:
        require(role in ('protocol', 'web', 'windows', 'apple', 'metadata') and files
                and all(re.fullmatch('[a-zA-Z0-9][a-zA-Z0-9_.-]*', n)
                        and re.fullmatch('[0-9a-f]{64}', d) for n, d in files.items()))
        from tools.release.candidate import contract
        return dict(repository=1306396623, run=str(recovery['run']), tag=recovery['ref'],
                    attempt=recovery['attempt'], sha=recovery['sha'], contract=contract(role),
                    build=str(recovery['build']), role=role, digests=files)
    run, sha, tag = e['GITHUB_RUN_ID'], e['GITHUB_SHA'], e['GITHUB_REF']
    attempt = e['GITHUB_RUN_ATTEMPT']
    auto = automatic_producer(e, role) or automatic_verifier(e) or automatic_publisher(e)
    manual_apple = (not auto and role == 'apple' and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch'
                    and e['GITHUB_JOB'] in ('native', 'apple-relay'))
    manual_windows = (not auto and role == 'windows' and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch'
                      and e['GITHUB_JOB'] in ('build-windows', 'windows-relay'))
    require(e['GITHUB_REPOSITORY_ID'] == '1306396623' and e['GITHUB_REPOSITORY'] == REPO
            and re.fullmatch('[1-9][0-9]*', attempt) and (attempt == '1' or auto)
            and (e.get('GITHUB_REF_PROTECTED') == 'true' or auto)
            and (e['GITHUB_EVENT_NAME'] == 'push' or manual_windows or manual_apple or auto)
            and (re.fullmatch(r'refs/tags/v\d+\.\d+\.\d+', tag) or (auto and candidate_refs.full_ref(tag))
                 or (manual_apple and tag == 'refs/heads/main'))
            and e['GITHUB_WORKFLOW_REF'] == REPO + '/.github/workflows/sdk-preview-release.yml@' + tag
            and re.fullmatch('[1-9][0-9]*', run) and re.fullmatch('[0-9a-f]{40}', sha)
            and re.fullmatch('[1-9][0-9]*', e['GITHUB_RUN_NUMBER'])
            and role in ('protocol', 'web', 'windows', 'apple', 'metadata')
            and files and all(re.fullmatch('[a-zA-Z0-9][a-zA-Z0-9_.-]*', n)
                              and re.fullmatch('[0-9a-f]{64}', d) for n, d in files.items()))
    from tools.release.candidate import contract
    context = dict(repository=1306396623, run=run, tag=tag, attempt=int(attempt), sha=sha, contract=contract(role),
                   build=e['GITHUB_RUN_NUMBER'], role=role, digests=files)
    if manual_apple:
        tree = e.get('EXPECTED_TREE', '') if e['GITHUB_JOB'] == 'apple-relay' else e.get('AXIOM_NATIVE_TREE', '')
        require(re.fullmatch('[0-9a-f]{40}', tree))
        if e['GITHUB_JOB'] == 'native':
            actual_tree = subprocess.check_output(
                ['git', 'rev-parse', 'HEAD^{tree}'], cwd=Path(__file__).resolve().parents[2], text=True).strip()
            require(actual_tree == tree)
        context['tree'] = tree
    return context


def seal(role, files, directory):
    context = binding(role, files)
    windows = role == 'windows' and os.name == 'nt'
    if windows:
        from tools.release.windows_work_root import directory as windows_directory
        base = windows_directory()
    else:
        base = Path(os.environ['RUNNER_TEMP'])
    root = base / ('sealed-' + context['run'])
    if windows:
        from tools.release import windows_private
        windows_private.ensure(root)
    else:
        root.mkdir(mode=0o700)
    if '-rc.' in context['tag']:
        from tools.release.approved_artifact import stage
        return stage(context, directory, root)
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
        if windows:
            cipher = tmp / 'sealed.age'
            encrypt_windows(packet, cipher, os.environ['AXIOM_RECIPIENT'])
            os.rename(cipher, root / 'sealed.age')
        else:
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
            and meta['name'] == f"axiom-{context['run']}-{context['attempt']}-{context['role']}"
            and meta['digest'] == 'sha256:' + checksum and 0 < meta['size_in_bytes'] <= LIMIT
            and run['id'] == int(context['run']) and run['repository_id'] == run['head_repository_id'] == 1306396623
            and run['head_sha'] == context['sha'])
    download('api.github.com', path + '/zip', dest, token)
    require(digest(dest) == checksum)


def restore(entries, directory):
    e = os.environ
    recovery = automatic_recovery(e)
    require(e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e.get('RUNNER_ARCH') == 'X64'
            and ((e.get('GITHUB_JOB') in ('verify-release', 'publish-web-first', 'publish',
                                          'publish-mcp', 'publish-protocol') and e['GITHUB_EVENT_NAME'] == 'push')
                 or automatic_publisher(e) or automatic_verifier(e)
                 or recovery is not None
                 or (e.get('GITHUB_JOB') == 'windows-relay' and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch'
                     and set(entries) == {'windows'})
                 or (e.get('GITHUB_JOB') == 'apple-relay' and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch'
                     and set(entries) == {'apple'})))
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        binary = None
        if '-rc.' not in (recovery['ref'] if recovery else e.get('GITHUB_REF', '')):
            binary = install(tmp)
            verify_recipient(binary)
        for role, (files, receipt) in entries.items():
            context = _binding(role, files, recovery)
            restore_packet(context, receipt, directory, binary, tmp)


def restore_packet(context, receipt, directory, binary, tmp):
    role, files = context['role'], context['digests']
    archive, cipher, packet = (tmp / (role + ext) for ext in ('.zip', '.age', '.tar'))
    fetch(context, receipt, archive)
    with zipfile.ZipFile(archive) as z:
        if '-rc.' in context['tag']:
            from tools.release.approved_artifact import verify
            return verify(z, context, directory)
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
