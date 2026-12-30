"""Create and check the automatic same-run publication manifest.

The verifier requires authenticated job and artifact API responses and an
immutable same-run Actions artifact upload by the completed verify job. The
caller must obtain the release asset bytes from the matching live release.
This module is not connected to a production workflow.
"""
import io
import json
import re
import stat
import zipfile

from tools.release import artifact_inventory, parallel_policy

NAME = 'axiom-release-batch.json'
WRITE_STEP = 'Record verified batch manifest'
UPLOAD_STEP = 'Retain immutable verified batch manifest'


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
    return (json.dumps(record, sort_keys=True, separators=(',', ':')) + '\n').encode('utf-8')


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
        if artifact['name'] != NAME:
            raise ValueError('Unexpected manifest artifact')
        captured = []
        def read(artifact_id):
            data = download(artifact_id)
            captured.append(data)
            return data
        artifact_inventory.verify(run_id=identity['run'], attempt=identity['attempt'], revision=identity['sha'],
                                  version=identity['version'], expected={NAME}, artifacts=[artifact],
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
