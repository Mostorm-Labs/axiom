"""Verify candidate job results and canonical same-run manifest bytes.

Callers must separately authenticate the API, actor, source ancestry, both tag
objects, artifact provenance/bytes, and exclusive publication lease. These
checks by themselves cannot authorize signing, tag creation, or publication.
"""
import hashlib
import json
import re

from tools.release import candidate_binding, package_inventory, producer_evidence, round_evidence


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
            or expected not in (expected_assets(binding), expected_assets(binding, include_mcp=True) if binding.scope == 'full' else set())):
        raise ValueError('Invalid candidate manifest')
    try:
        record = json.loads(data)
        if not isinstance(record, dict) or set(record) != {'repository_id','run','attempt','sha','ref','build','digests'}:
            raise ValueError('Unexpected manifest fields')
        canonical = (json.dumps(record, sort_keys=True, separators=(',', ':')) + '\n').encode('utf-8')
        if data != canonical:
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
