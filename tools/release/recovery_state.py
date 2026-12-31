"""Read and authenticate the live state used for a same-batch upload resume.

API and download callbacks must use authenticated GitHub responses. This
module performs no writes and supplies the publication and recovery workflows.
"""
from tools.release import candidate_refs
import hashlib
import re

from tools.release import batch_manifest, parallel_policy


def items(api, path, field=None):
    result, total = [], None
    for page in range(1, 101):
        response = api(path + ('&' if '?' in path else '?') + f'per_page=100&page={page}')
        if field:
            entries = response[field]
            count = response['total_count']
            if type(count) is not int or count < 0 or (total is not None and total != count):
                raise ValueError('Incomplete GitHub listing')
            total = count
        else:
            entries = response
        if not isinstance(entries, list) or len(entries) > 100:
            raise ValueError('Incomplete GitHub listing')
        result.extend(entries)
        if field and len(result) > total:
            raise ValueError('Incomplete GitHub listing')
        if len(entries) < 100:
            if field and len(result) != total:
                raise ValueError('Incomplete GitHub listing')
            ids = [entry['id'] for entry in result]
            if any(type(key) is not int or key < 1 for key in ids) or len(ids) != len(set(ids)):
                raise ValueError('Ambiguous GitHub listing')
            return result
    raise ValueError('GitHub listing exceeds safety limit')


def tag_ref(identity, api):
    if '-rc.' in identity['ref']:
        candidate_refs.check_origin(identity,api)
    tag = candidate_refs.release_tag(identity)
    ref = api('git/ref/tags/' + tag)['object']
    if ref['type'] != 'tag' or not re.fullmatch('[0-9a-f]{40}', ref['sha']):
        raise ValueError('Annotated tag required')
    tag_object = api('git/tags/' + ref['sha'])
    if (tag_object['tag'] != tag or tag_object['object']['type'] != 'commit'
            or tag_object['object']['sha'] != identity['sha']):
        raise ValueError('Release tag changed')
    return ref


def authenticate_manifest(identity, digests, expected, api, artifact_bytes, release_asset):
    if '-rc.' in identity['ref']:
        winner = candidate_refs.check_origin(identity,api)
        if hashlib.sha256(release_asset).hexdigest() != winner.manifest_sha256:
            raise ValueError('Promotion manifest mismatch')
    jobs = items(api, f"actions/runs/{identity['run']}/attempts/{identity['attempt']}/jobs", 'jobs')
    verify_jobs = [job for job in jobs if job['name'] == 'sdk / verify-release']
    if len(verify_jobs) != 1:
        raise ValueError('Missing or ambiguous manifest producer')
    artifacts = items(api, f"actions/runs/{identity['run']}/artifacts", 'artifacts')
    artifact_name = batch_manifest.artifact_name(identity['attempt'])
    entries = [item for item in artifacts if item['name'] == artifact_name]
    if len(entries) != 1:
        raise ValueError('Missing or ambiguous manifest artifact')
    artifact = api('actions/artifacts/' + str(entries[0]['id']))
    if artifact['id'] != entries[0]['id']:
        raise ValueError('Manifest artifact identity changed')
    receipt = dict(name=artifact_name, artifact_id=artifact['id'], run_id=identity['run'],
                   attempt=identity['attempt'], revision=identity['sha'], version=identity['version'],
                   digest=artifact['digest'])
    return batch_manifest.verify(identity=identity, digests=digests, expected=expected,
                                 job=verify_jobs[0], artifact=artifact, receipt=receipt,
                                 download=artifact_bytes, release_asset=release_asset)


def collect(*, identity, facts, digests, expected, api, artifact_bytes, asset_bytes):
    """Return live snapshot and full digest map after same-run manifest verification."""
    try:
        if not parallel_policy.ready('publish', identity, facts):
            raise ValueError('Unverified original release run')
        tag = candidate_refs.release_tag(identity)
        tag_ref(identity, api)
        # The by-tag endpoint documents published releases only. A token with
        # push access must list releases to see drafts before recovery.
        releases = items(api, 'releases')
        matches = [item for item in releases if item['tag_name'] == tag]
        if len(matches) != 1:
            raise ValueError('Missing or ambiguous release')
        release = matches[0]
        data = batch_manifest.contents(identity, digests, expected)
        body = release['body']
        if (type(release['id']) is not int or release['id'] < 1 or release['tag_name'] != tag
                or release['name'] != f"Axiom SDK {identity['version']}.{identity['build']}"
                or release['prerelease'] is not False
                or release['author']['login'] != 'github-actions[bot]' or release['author']['id'] != 41898282
                or not isinstance(body, str) or body != batch_manifest.release_body(identity, data)):
            raise ValueError('Invalid release identity')
        assets = items(api, 'releases/' + str(release['id']) + '/assets')
        names = [item['name'] for item in assets]
        if len(names) != len(set(names)):
            raise ValueError('Duplicate release asset')
        matches = [item for item in assets if item['name'] == batch_manifest.NAME]
        if not matches:
            if release['draft'] is not True or assets:
                raise ValueError('Missing release batch manifest')
            # The marker is accepted only for an empty draft and only after the
            # immutable same-run Actions artifact is authenticated below.
            remote = data
        else:
            if (len(matches) != 1 or matches[0]['state'] != 'uploaded' or type(matches[0]['size']) is not int
                    or not 0 < matches[0]['size'] <= 65536):
                raise ValueError('Missing release batch manifest')
            remote = asset_bytes(matches[0]['id'])
            if (not isinstance(remote, bytes) or len(remote) != matches[0]['size']
                    or matches[0]['digest'] != 'sha256:' + hashlib.sha256(remote).hexdigest()):
                raise ValueError('Release manifest digest mismatch')
        binding = authenticate_manifest(identity, digests, expected, api, artifact_bytes, remote)
        full_digests = digests | {batch_manifest.NAME: hashlib.sha256(remote).hexdigest()}
        return {'release': dict(id=release['id'], tag_name=tag, draft=release['draft'],
                                asset_count=len(assets), batch=binding),
                'assets': assets, 'tag_sha': identity['sha'], 'digests': full_digests}
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Incomplete recovery state') from error
