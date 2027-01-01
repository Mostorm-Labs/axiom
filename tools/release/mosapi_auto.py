"""Authenticate a new automatic release before its optional MosAPI mirror.

Read-only validation finishes before the caller exposes the MosAPI token. It
binds the published release to the original complete job attempt and, for a
recovery, to the successful recovery job and its original-batch annotation.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from tools.release import candidate_refs
from tools.release import (batch_manifest, github_read, mosapi, notification_recovery, package_inventory,
    pagination, publication_notice, recovery_state, round_evidence, tag_admission, trusted_run, version_release)


def version_pr_evidence(identity, api):
    sha = identity['sha']
    pulls = pagination.collect(api, 'commits/'+sha+'/pulls?per_page=100')
    if len(pulls) != 1 or type(pulls[0].get('number')) is not int:
        raise ValueError('Missing or ambiguous version PR')
    pr = api('pulls/'+str(pulls[0]['number']))
    head, base = pr['head']['sha'], pr['base']['sha']
    history = pagination.collect(api, 'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha='+head+'&per_page=100', 'workflow_runs')
    gate = version_release.latest_verification({'workflow_runs':history, 'total_count':len(history)}, pr['number'], base)
    parts = gate['display_title'].split()
    if len(parts) != 7 or parts[:3] != ['verify', '#'+str(pr['number']), 'main'] or parts[3] != base:
        raise ValueError('Invalid version PR gate identity')
    verified_base, verified_pr = version_release.evidence(sha, parts[4], gate['id'], identity['version'], api=api)
    if not tag_admission.version_scope_verified(verified_base, verified_pr['head']['sha']):
        raise ValueError('Version PR scope differs')


def validate(*, source_run, source_attempt, publisher_run, publisher_attempt, api, artifact_bytes, asset_bytes):
    if any(type(n) is not int or n < 1 for n in (source_run, source_attempt, publisher_run, publisher_attempt)):
        raise ValueError('Invalid release or publisher attempt')
    original = api(f'actions/runs/{source_run}/attempts/{source_attempt}')
    actor, trigger = original['actor'], original['triggering_actor']
    version_release.run_actors(api, {'actor':actor['login'], 'actor_id':actor['id'],
                                    'triggering_actor':trigger['login']}, original)
    tag, sha = original['head_branch'], original['head_sha']
    if (original['id'] != source_run or original['run_attempt'] != source_attempt
            or original['status'] != 'completed' or not isinstance(tag, str)
            or not candidate_refs.full_ref('refs/tags/'+tag)
            or not isinstance(sha, str) or not re.fullmatch(tag_admission.SHA, sha)):
        raise ValueError('Invalid original release source')
    main = api('branches/main')['commit']['sha']
    if not isinstance(main, str) or not re.fullmatch(tag_admission.SHA, main) or not trusted_run.ancestor(api, sha, main):
        raise ValueError('Release is outside main')
    identity = dict(repository_id=tag_admission.REPOSITORY_ID, event=original['event'], actor=actor['login'],
        actor_id=actor['id'], triggering_actor=trigger['login'], authorized=True, run=source_run,
        attempt=source_attempt, build=original['run_number'], sha=sha, main_contains_sha=True,
        tag_sha=sha, ref='refs/tags/'+tag, version=candidate_refs.version_of('refs/tags/'+tag))
    recovery_state.tag_ref(identity, api)
    jobs = recovery_state.items(api, f'actions/runs/{source_run}/attempts/{source_attempt}/jobs', 'jobs')
    facts = round_evidence.validate(identity=identity, run=original, jobs=jobs, total_count=len(jobs))
    if '-rc.' in tag:
        if original['conclusion'] != 'success' or source_run == publisher_run:
            raise ValueError('Expected a promoted candidate')
        winner = candidate_refs.check_origin(identity,api)
        tag = candidate_refs.release_tag(identity)
    else:
        version_pr_evidence(identity, api)
    release = api('releases/tags/'+tag)
    if type(release.get('id')) is not int or release['id'] < 1:
        raise ValueError('Invalid published release')
    assets = recovery_state.items(api, 'releases/'+str(release['id'])+'/assets')
    release = dict(release, assets=assets)
    if '-rc.' in identity['ref']:
        # This listener runs on main. Use the original public manifest, not
        # the checkout or current release history. verify() also authenticates
        # the same bytes against the original verification job.
        entry, = [item for item in assets if item['name'] == batch_manifest.NAME]
        raw = asset_bytes(entry['id'])
        if not 0 < len(raw) <= 65536 or hashlib.sha256(raw).hexdigest() != winner.manifest_sha256:
            raise ValueError('Wrong MosAPI batch manifest')
        identity = batch_manifest.with_notes(identity, json.loads(raw))
        if release['body'] != batch_manifest.release_body(identity, raw):
            raise ValueError('Published release notes differ from the candidate')
    expected = package_inventory.EXPECTED | {'SHA256SUMS','release.json'}
    files = {}
    for name in expected:
        matching = [item for item in assets if item.get('name') == name]
        if len(matching) != 1 or not re.fullmatch('sha256:[0-9a-f]{64}', matching[0].get('digest', '')):
            raise ValueError('Missing or ambiguous published asset')
        files[name] = matching[0]['digest'].removeprefix('sha256:')
    digest = hashlib.sha256(batch_manifest.contents(identity, files, expected)).hexdigest()
    publisher = notification_recovery.publication_source(event={'publication_run':publisher_run,
        'publication_attempt':publisher_attempt}, identity=identity, digest=digest, release_id=release['id'], api=api)
    if publisher is None and original.get('conclusion') != 'success':
        raise ValueError('Original release did not complete successfully')
    publication_notice.verify(identity=identity, facts=facts, files=files, release_id=release['id'],
        manifest_digest=digest, api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes, publisher=publisher)
    return identity, release


def recovered_source(publisher_run, publisher_attempt, api):
    jobs = recovery_state.items(api, f'actions/runs/{publisher_run}/attempts/{publisher_attempt}/jobs', 'jobs')
    matches = [job for job in jobs if job.get('name') == 'Resume same-batch publication'
               and job.get('status') == 'completed' and job.get('conclusion') == 'success']
    if len(matches) != 1:
        raise ValueError('No successful original-batch recovery')
    notes = pagination.collect(api, f"check-runs/{matches[0]['id']}/annotations?per_page=100", annotation=True)
    pattern = r'Verified recovered batch ([1-9][0-9]*)/([1-9][0-9]*)/([0-9a-f]{40})/([0-9a-f]{64})/([1-9][0-9]*)'
    found = [re.fullmatch(pattern, note.get('message', '')) for note in notes if isinstance(note.get('message'), str)]
    found = [item for item in found if item]
    if len(found) != 1:
        raise ValueError('Missing or ambiguous recovery batch annotation')
    return int(found[0][1]), int(found[0][2])


def controller(environ, api):
    repo = tag_admission.REPOSITORY
    sha = environ.get('GITHUB_SHA', '')
    run, attempt = environ.get('GITHUB_RUN_ID', ''), environ.get('GITHUB_RUN_ATTEMPT', '')
    event = environ.get('GITHUB_EVENT_NAME')
    if (environ.get('GITHUB_REPOSITORY') != repo or environ.get('GITHUB_REPOSITORY_ID') != str(tag_admission.REPOSITORY_ID)
            or environ.get('GITHUB_REF') != 'refs/heads/main'
            or environ.get('GITHUB_WORKFLOW_REF') != repo+'/.github/workflows/sdk-mosapi.yml@refs/heads/main'
            or environ.get('GITHUB_WORKFLOW_SHA') != sha or not re.fullmatch(tag_admission.SHA, sha)
            or not re.fullmatch('[1-9][0-9]*', run) or not re.fullmatch('[1-9][0-9]*', attempt)
            or event not in ('workflow_run', 'workflow_dispatch') or environ.get('GITHUB_JOB') != 'deliver-auto'
            or environ.get('RUNNER_ENVIRONMENT') != 'github-hosted' or environ.get('RUNNER_OS') != 'Linux'
            or environ.get('RUNNER_ARCH') != 'X64' or not environ.get('RUNNER_NAME')):
        raise ValueError('Untrusted MosAPI controller')
    current = api(f'actions/runs/{run}/attempts/{attempt}')
    main = api('branches/main')['commit']['sha']
    if (current['id'] != int(run) or current['run_attempt'] != int(attempt)
            or current['path'] != '.github/workflows/sdk-mosapi.yml' or current['event'] != event
            or current['head_branch'] != 'main' or current['head_sha'] != sha or current['status'] != 'in_progress'
            or current['repository']['id'] != tag_admission.REPOSITORY_ID
            or current['head_repository']['id'] != tag_admission.REPOSITORY_ID
            or not trusted_run.ancestor(api, sha, main)):
        raise ValueError('Untrusted live MosAPI run')
    jobs = recovery_state.items(api, f'actions/runs/{run}/attempts/{attempt}/jobs', 'jobs')
    assigned = [job for job in jobs if job.get('name') == 'Deliver verified MosAPI batch']
    if len(assigned) != 1:
        raise ValueError('Missing or ambiguous MosAPI assignment')
    job = assigned[0]
    if (job.get('status') != 'in_progress' or job.get('run_id') != int(run) or job.get('run_attempt') != int(attempt)
            or job.get('head_sha') != sha or type(job.get('runner_id')) is not int or job['runner_id'] < 1
            or job.get('runner_name') != environ['RUNNER_NAME'] or job.get('runner_group_name') != 'GitHub Actions'
            or 'ubuntu-24.04' not in job.get('labels', [])):
        raise ValueError('Untrusted MosAPI runner')
    if event == 'workflow_dispatch':
        version_release.run_actors(api, {'actor':environ['GITHUB_ACTOR'], 'actor_id':int(environ['GITHUB_ACTOR_ID']),
                                        'triggering_actor':environ['GITHUB_TRIGGERING_ACTOR']}, current)


def main(environ):
    if environ.get('MOSAPI_ENABLED', '').lower() != 'true':
        raise ValueError('MosAPI is disabled')
    reader = github_read.GitHubRead(environ['GH_TOKEN'])
    controller(environ, reader.api)
    name = 'axiom-release-mosapi'
    tag_admission.protected_environment(reader.api('environments/'+name),
        reader.api('environments/'+name+'/deployment-branch-policies?per_page=100'), name)
    kind = environ.get('SOURCE_PATH', '')
    run, attempt = environ.get('SOURCE_RUN', ''), environ.get('SOURCE_ATTEMPT', '')
    if environ.get('GITHUB_EVENT_NAME') == 'workflow_dispatch':
        source_run, source_attempt = environ.get('ORIGINAL_RUN', ''), environ.get('ORIGINAL_ATTEMPT', '')
        run, attempt = environ.get('PUBLISHER_RUN', ''), environ.get('PUBLISHER_ATTEMPT', '')
    elif environ.get('GITHUB_EVENT_NAME') == 'workflow_run':
        if kind not in ('.github/workflows/sdk-preview-release.yml', '.github/workflows/release-recovery.yml'):
            raise ValueError('Unexpected MosAPI source workflow')
        if not re.fullmatch('[1-9][0-9]*', run) or not re.fullmatch('[1-9][0-9]*', attempt):
            raise ValueError('Invalid MosAPI source run')
        if kind.endswith('/release-recovery.yml'):
            source_run, source_attempt = map(str, recovered_source(int(run), int(attempt), reader.api))
        else:
            source_run, source_attempt = run, attempt
    else:
        raise ValueError('Unexpected MosAPI event')
    if any(not re.fullmatch('[1-9][0-9]*', value or '') for value in (source_run, source_attempt, run, attempt)):
        raise ValueError('Exact original and publisher attempts are required')
    identity, release = validate(source_run=int(source_run), source_attempt=int(source_attempt),
        publisher_run=int(run), publisher_attempt=int(attempt), api=reader.api,
        artifact_bytes=reader.artifact, asset_bytes=reader.asset)
    requested = environ.get('TAG', '')
    tag = candidate_refs.release_tag(identity)
    if requested and requested != tag:
        raise ValueError('Requested tag differs from verified release')
    folder = Path(environ['RUNNER_TEMP'])/'mosapi'
    if folder.exists() or folder.is_symlink(): raise ValueError('Unexpected MosAPI staging path')
    folder.mkdir(mode=0o700)
    try:
        subprocess.run(['gh','release','download',tag,'--repo',tag_admission.REPOSITORY,'--dir',str(folder),
                        *(arg for name in mosapi.FILES for arg in ('--pattern',name))], check=True)
        mosapi.verify_files(folder, release, tag, identity['sha'], identity['build'], verified_tag=True)
        recovery_state.tag_ref(identity, reader.api)
        (folder/'sha').write_text(identity['sha'])
        (folder/'tag').write_text(tag)
        receipt = dict(body_sha256=mosapi.digest(release['body'].encode()), changelist=identity['changelist']) \
            if 'changelist' in identity else True
        (folder/'automatic').write_text(json.dumps(receipt))
        if environ.get('GITHUB_OUTPUT'):
            with open(environ['GITHUB_OUTPUT'],'a') as output:
                print('ready=true\nautomatic=true\ntag='+tag, file=output)
    except Exception:
        import shutil
        shutil.rmtree(folder)
        raise
    print('Verified automatic release for MosAPI mirroring')


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('MosAPI admission failed; no delivery was attempted')
