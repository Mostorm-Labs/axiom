"""Reconstruct delivery references from an authenticated original run only."""
import io
import json
import re
import stat
import zipfile

from tools.release import batch_manifest, package_inventory, pagination, parallel_policy, recovery_state


class RecoveryUnavailable(ValueError):
    pass


def collect(*, identity, facts, include_mcp, api, artifact_bytes):
    if not parallel_policy.ready('publish', identity, facts) or type(include_mcp) is not bool:
        raise ValueError('Unverified recovery batch')
    run, attempt = identity['run'], identity['attempt']
    artifacts = recovery_state.items(api, f'actions/runs/{run}/artifacts', 'artifacts')
    names = {role:f'axiom-{run}-{attempt}-{role}' for role in ('web', 'windows', 'apple', 'metadata', 'protocol')}
    names['manifest'] = batch_manifest.artifact_name(attempt)
    selected = {}
    for role, name in names.items():
        matches = [item for item in artifacts if item['name'] == name]
        if not matches:
            raise RecoveryUnavailable('Original batch artifacts are unavailable or expired')
        if len(matches) != 1:
            raise ValueError('Missing or ambiguous recovery artifact')
        selected[role] = api('actions/artifacts/' + str(matches[0]['id']))
        item = selected[role]
        if item['expired'] is True:
            raise RecoveryUnavailable('Original batch artifacts are unavailable or expired')
        if (item['id'] != matches[0]['id'] or item['name'] != name or item['expired'] is not False
                or not re.fullmatch('sha256:[0-9a-f]{64}', item['digest'])
                or item['workflow_run']['id'] != run or item['workflow_run']['head_sha'] != identity['sha']
                or item['workflow_run']['repository_id'] != 1306396623
                or item['workflow_run']['head_repository_id'] != 1306396623):
            raise ValueError('Untrusted recovery artifact')
    jobs = recovery_state.items(api, f'actions/runs/{run}/attempts/{attempt}/jobs', 'jobs')
    verify_jobs = [job for job in jobs if job['name'] == 'sdk / verify-release']
    web_jobs = [job for job in jobs if job['name'] == 'sdk / Build and verify web']
    if len(verify_jobs) != 1 or len(web_jobs) != 1:
        raise ValueError('Missing recovery producer')
    item = selected['manifest']
    blob = artifact_bytes(item['id'])
    with zipfile.ZipFile(io.BytesIO(blob)) as archive:
        entries = archive.infolist()
        if (len(entries) != 1 or entries[0].filename != batch_manifest.NAME or entries[0].is_dir()
                or stat.S_ISLNK(entries[0].external_attr >> 16) or entries[0].file_size > 65536):
            raise ValueError('Invalid recovery manifest archive')
        data = archive.read(entries[0])
    record = json.loads(data)
    expected = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
    digests = record['digests']
    receipt = dict(name=item['name'], artifact_id=item['id'], run_id=run, attempt=attempt,
                   revision=identity['sha'], version=identity['version'], digest=item['digest'])
    batch_manifest.verify(identity=batch_manifest.with_notes(identity, record),
                          digests=digests, expected=expected, job=verify_jobs[0],
                          artifact=item, receipt=receipt, download=lambda _:blob, release_asset=data)
    files = dict(digests)
    if include_mcp:
        web = web_jobs[0]
        if (web['run_id'] != run or web['run_attempt'] != attempt or web['head_sha'] != identity['sha']
                or web['status'] != 'completed' or web['conclusion'] != 'success'):
            raise ValueError('Untrusted MCP producer')
        notes = pagination.collect(api, f"check-runs/{web['id']}/annotations?per_page=100", annotation=True)
        prefix = 'Verified axiom-mcp.tgz SHA256 '
        hashes = [item['message'].removeprefix(prefix) for item in notes
                  if isinstance(item.get('message'), str) and item['message'].startswith(prefix)]
        if len(hashes) != 1 or not re.fullmatch('[0-9a-f]{64}', hashes[0]):
            raise ValueError('Missing or ambiguous MCP digest')
        files['axiom-mcp.tgz'] = hashes[0]
    def reference(role):
        item = selected[role]
        return str(item['id']) + ':' + item['digest'].removeprefix('sha256:')
    payload = {'files':files, 'artifacts':{role:reference(role) for role in ('web','windows','apple')}}
    if 'changelist' in record:
        payload['changelist'] = record['changelist']
    return payload, reference('metadata')
