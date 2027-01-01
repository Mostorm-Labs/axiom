"""Verify candidate job results and canonical same-run manifest bytes.

Callers must separately authenticate the API, actor, source ancestry, both tag
objects, artifact provenance/bytes, and exclusive publication lease. These
checks by themselves cannot authorize signing, tag creation, or publication.
"""
import hashlib
import json
import re

from tools.ci import changelist
from tools.release import batch_manifest, candidate_binding, package_inventory, producer_evidence, round_evidence


def verify_jobs(binding, run, jobs, total_count):
    if not isinstance(binding, candidate_binding.Binding) or binding.scope != 'full':
        raise ValueError('Invalid candidate binding')
    try:
        if (not isinstance(run, dict) or run['id'] != binding.run or type(run['id']) is not int
                or run['run_attempt'] != binding.attempt or type(run['run_attempt']) is not int
                or run['run_number'] != binding.build or type(run['run_number']) is not int
                or run['head_sha'] != binding.sha or run['head_branch'] != binding.candidate
                or run['event'] != 'push' or run['path'] != '.github/workflows/sdk-preview-release.yml'
                or run['status'] != 'completed' or run['conclusion'] != 'success'
                or run['repository']['id'] != 1306396623 or run['head_repository']['id'] != 1306396623):
            raise ValueError('Candidate run not eligible')
        producer_evidence.validate(run_id=binding.run, revision=binding.sha, attempt=binding.attempt,
                                   total_count=total_count, jobs=jobs)
        for name, steps in round_evidence.EXTRA.items():
            found = [job for job in jobs if job.get('name') == name]
            if len(found) != 1:
                raise ValueError('Missing or ambiguous candidate job')
            job = found[0]
            if (type(job['run_id']) is not int or type(job['run_attempt']) is not int
                    or job['run_id'] != binding.run or job['run_attempt'] != binding.attempt
                    or job['head_sha'] != binding.sha or job['status'] != 'completed'
                    or job['conclusion'] != 'success' or type(job['runner_id']) is not int or job['runner_id'] < 1):
                raise ValueError('Unsuccessful candidate job')
            numbers = []
            for label in steps:
                selected = [step for step in job['steps'] if step.get('name') == label]
                if (len(selected) != 1 or selected[0]['status'] != 'completed'
                        or selected[0]['conclusion'] != 'success' or type(selected[0]['number']) is not int):
                    raise ValueError('Missing or unsuccessful candidate step')
                numbers.append(selected[0]['number'])
            if numbers != sorted(set(numbers)) or any(n < 1 for n in numbers):
                raise ValueError('Candidate steps out of order')
        return True
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Malformed candidate evidence') from error


def expected_assets(binding, *, include_mcp=False):
    if not isinstance(binding, candidate_binding.Binding) or type(include_mcp) is not bool:
        raise ValueError('Invalid candidate asset scope')
    if binding.scope == 'web':
        if include_mcp:
            raise ValueError('Web candidate cannot include MCP')
        return {'mostorm-axiom-' + binding.version + '.tgz'}
    files = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
    return files | ({'axiom-mcp.tgz'} if include_mcp else set())


def verify_manifest(binding, data, expected):
    if (not isinstance(binding, candidate_binding.Binding) or not isinstance(data, bytes)
            or not 0 < len(data) <= 65536 or hashlib.sha256(data).hexdigest() != binding.manifest_sha256
            or not isinstance(expected, set)
            or expected != expected_assets(binding)):
        raise ValueError('Invalid candidate manifest')
    try:
        record = json.loads(data)
        keys = {'repository_id','run','attempt','sha','ref','build','digests'}
        if not isinstance(record, dict) or set(record) not in (keys, keys | {'changelist'}):
            raise ValueError('Unexpected manifest fields')
        if 'changelist' in record:
            changelist.checked(record['changelist'], binding.scope)
        if data != batch_manifest.encode(record):
            raise ValueError('Noncanonical manifest')
        if (type(record['repository_id']) is not int or record['repository_id'] != 1306396623
                or any(type(record[k]) is not int for k in ('run','attempt','build'))
                or (record['run'], record['attempt'], record['sha'], record['ref'], record['build']) !=
                   (binding.run, binding.attempt, binding.sha, 'refs/tags/'+binding.candidate, binding.build)):
            raise ValueError('Manifest belongs to another candidate')
        digests = record['digests']
        if (not isinstance(digests, dict) or set(digests) != expected
                or any(not isinstance(k, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', k)
                       or not isinstance(v, str) or not re.fullmatch(r'[0-9a-f]{64}', v)
                       for k, v in digests.items())):
            raise ValueError('Invalid candidate asset set')
        return digests.copy()
    except (KeyError, TypeError, ValueError, json.JSONDecodeError) as error:
        raise ValueError('Invalid candidate manifest evidence') from error


def verify_manifest_artifact(binding, *, job, artifact, download, expected):
    """Verify an authenticated API artifact and its exact candidate manifest.

    The caller must have authenticated the original candidate run and producer
    jobs, the source ref and the complete artifact listing. No plaintext SDK
    archive is downloaded or exposed by this operation.
    """
    import io
    import stat
    import zipfile
    from tools.release import artifact_inventory, batch_manifest
    try:
        if (not isinstance(binding, candidate_binding.Binding) or job['name'] != 'sdk / verify-release'
                or job['run_id'] != binding.run or job['run_attempt'] != binding.attempt
                or job['head_sha'] != binding.sha or job['status'] != 'completed' or job['conclusion'] != 'success'):
            raise ValueError('Untrusted manifest producer')
        for label in (batch_manifest.WRITE_STEP, batch_manifest.UPLOAD_STEP):
            steps = [step for step in job['steps'] if step.get('name') == label]
            if len(steps) != 1 or steps[0]['status'] != 'completed' or steps[0]['conclusion'] != 'success':
                raise ValueError('Missing manifest proof')
        name = batch_manifest.artifact_name(binding.attempt)
        if artifact['name'] != name:
            raise ValueError('Wrong candidate manifest artifact')
        receipt = dict(name=name,artifact_id=artifact['id'],run_id=binding.run,attempt=binding.attempt,
                       revision=binding.sha,version=binding.version,digest=artifact['digest'])
        captured = []
        def read(artifact_id):
            data = download(artifact_id)
            captured.append(data)
            return data
        artifact_inventory.verify(run_id=binding.run,attempt=binding.attempt,revision=binding.sha,
                                  version=binding.version,expected={name},artifacts=[artifact],
                                  receipts=[receipt],read=read)
        if len(captured) != 1:
            raise ValueError('Ambiguous candidate manifest bytes')
        with zipfile.ZipFile(io.BytesIO(captured[0])) as archive:
            entries = archive.infolist()
            if (len(entries) != 1 or entries[0].filename != batch_manifest.NAME or entries[0].is_dir()
                    or stat.S_ISLNK(entries[0].external_attr >> 16) or entries[0].file_size > 65536):
                raise ValueError('Unexpected candidate manifest archive')
            data = archive.read(entries[0])
        return verify_manifest(binding,data,expected)
    except (KeyError, TypeError, AttributeError, zipfile.BadZipFile) as error:
        raise ValueError('Malformed candidate artifact evidence') from error
