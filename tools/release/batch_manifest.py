"""Create and check the automatic same-run publication manifest.

The verifier requires authenticated job and artifact API responses and an
immutable same-run Actions artifact upload by the completed verify job. The
caller must obtain the release asset bytes from the matching live release.
The publication and recovery workflows use this verifier.
"""
import io
import hashlib
import json
import re
import stat
import zipfile

from tools.ci import changelist
from tools.release import artifact_inventory, parallel_policy

NAME = 'axiom-release-batch.json'
WRITE_STEP = 'Record verified batch manifest'
UPLOAD_STEP = 'Retain immutable verified batch manifest'


def artifact_name(attempt):
    if type(attempt) is not int or attempt < 1:
        raise ValueError('Invalid manifest attempt')
    return f'axiom-release-batch-{attempt}.json'


def marker(data):
    """Bind an initially empty draft to an authenticated same-run manifest."""
    if not isinstance(data, bytes) or not 0 < len(data) <= 65536:
        raise ValueError('Invalid batch manifest')
    return '<!-- axiom-batch-sha256:' + hashlib.sha256(data).hexdigest() + ' -->'


def release_body(identity, data):
    if not parallel_policy.valid_identity(identity):
        raise ValueError('Invalid release identity')
    return ((identity['changelist'] + '\n\n' if 'changelist' in identity else '') +
            f"Axiom SDK {identity['version']}.{identity['build']}\n\n"
            f"Source commit: `{identity['sha']}`\n\n"
            f"[Verified workflow run](https://github.com/Mostorm-Labs/axiom/actions/runs/{identity['run']})\n\n"
            + marker(data) + '\n')


def with_notes(identity, record):
    """Copy only the reviewed text. Existing byte-for-byte batch checks authenticate it."""
    if 'changelist' not in record:
        return identity
    if '-rc.' not in identity['ref']:
        raise ValueError('Unexpected candidate notes on a historical release')
    return dict(identity, changelist=changelist.checked(record['changelist'], 'full'))


def encode(record):
    return (json.dumps(record, sort_keys=True, separators=(',', ':')) + '\n').encode('utf-8')


def contents(identity, digests, expected):
    if (not parallel_policy.valid_identity(identity) or not isinstance(expected, set) or not expected
            or NAME in expected or not isinstance(digests, dict) or set(digests) != expected
            or any(not isinstance(name, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', name)
                   or not isinstance(value, str) or not re.fullmatch('[0-9a-f]{64}', value)
                   for name, value in digests.items())):
        raise ValueError('Invalid batch manifest inputs')
    record = {'repository_id': 1306396623, 'run': identity['run'], 'attempt': identity['attempt'],
              'sha': identity['sha'], 'ref': identity['ref'], 'build': identity['build'],
              'digests': digests}
    if 'changelist' in identity:
        record['changelist'] = with_notes(identity, identity)['changelist']
    return encode(record)


def verify(*, identity, digests, expected, job, artifact, receipt, download, release_asset):
    try:
        if (job['name'] != 'sdk / verify-release' or job['run_id'] != identity['run']
                or job['run_attempt'] != identity['attempt'] or job['head_sha'] != identity['sha']
                or job['status'] != 'completed' or job['conclusion'] != 'success'
                or type(job['runner_id']) is not int or job['runner_id'] < 1):
            raise ValueError('Untrusted manifest producer')
        for name in (WRITE_STEP, UPLOAD_STEP):
            matches = [step for step in job['steps'] if step['name'] == name]
            if len(matches) != 1 or matches[0]['status'] != 'completed' or matches[0]['conclusion'] != 'success':
                raise ValueError('Missing manifest step')
        expected_name = artifact_name(identity['attempt'])
        if artifact['name'] != expected_name:
            raise ValueError('Unexpected manifest artifact')
        captured = []
        def read(artifact_id):
            data = download(artifact_id)
            captured.append(data)
            return data
        artifact_inventory.verify(run_id=identity['run'], attempt=identity['attempt'], revision=identity['sha'],
                                  version=identity['version'], expected={expected_name}, artifacts=[artifact],
                                  receipts=[receipt], read=read)
        with zipfile.ZipFile(io.BytesIO(captured[0])) as archive:
            entries = archive.infolist()
            if (len(entries) != 1 or entries[0].filename != NAME or entries[0].is_dir()
                    or stat.S_ISLNK(entries[0].external_attr >> 16) or entries[0].file_size > 65536):
                raise ValueError('Unexpected manifest archive')
            data = archive.read(entries[0])
        if data != contents(identity, digests, expected) or data != release_asset:
            raise ValueError('Manifest differs from the verified batch')
        return {key: identity[key] for key in ('run', 'attempt', 'sha', 'ref', 'build')}
    except (KeyError, TypeError, AttributeError, zipfile.BadZipFile) as error:
        raise ValueError('Malformed manifest evidence') from error


def write_verified(directory, output, *, identity, digests, expected):
    """Create the manifest only after re-reading every already verified asset."""
    import hashlib
    import os
    from pathlib import Path
    root, target = Path(directory), Path(output)
    if not root.is_dir() or root.is_symlink() or target.exists() or target.is_symlink():
        raise ValueError('Invalid manifest staging path')
    data = contents(identity, digests, expected)
    for name in sorted(expected):
        path = root/name
        if path.is_symlink():
            raise ValueError('Unsafe verified asset')
        try:
            fd = os.open(path, os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0))
        except OSError:
            raise ValueError('Cannot open verified asset') from None
        with os.fdopen(fd, 'rb') as stream:
            info = os.fstat(stream.fileno())
            if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
                raise ValueError('Unsafe verified asset')
            if hashlib.file_digest(stream, 'sha256').hexdigest() != digests[name]:
                raise ValueError('Verified asset changed before manifest')
    with target.open('xb') as stream:
        stream.write(data)
    return data
