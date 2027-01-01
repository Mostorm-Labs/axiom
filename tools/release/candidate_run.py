"""Authenticate an original candidate before promotion or same-batch delivery."""
import hashlib
import io
import re
import stat
import zipfile

from tools.release import (batch_manifest, candidate_binding, candidate_evidence, candidate_refs,
                           pagination, recovery_state, trusted_run, version_release)

WORKFLOW = '.github/workflows/sdk-preview-release.yml'
WEB_JOB = 'web-candidate / Build verified Web candidate'
WEB_STEPS = ('Check candidate source and scope', 'Build Web and verify package consumers',
             'Verify original Web tarball', 'Retain verified Web tarball',
             batch_manifest.WRITE_STEP, batch_manifest.UPLOAD_STEP, 'Remove Web candidate staging')


def require(value):
    if not value:
        raise ValueError('Candidate evidence is missing or inconsistent')


def job_success(jobs, name, labels, run):
    matches = [job for job in jobs if job['name'] == name]
    require(len(matches) == 1)
    job = matches[0]
    require(job['run_id'] == run['id'] and job['run_attempt'] == run['run_attempt']
            and job['head_sha'] == run['head_sha'] and job['status'] == 'completed'
            and job['conclusion'] == 'success' and type(job['runner_id']) is int and job['runner_id'] > 0
            and job['runner_group_name'] == 'GitHub Actions' and 'ubuntu-24.04' in job['labels'])
    last = 0
    for label in labels:
        steps = [s for s in job['steps'] if s['name'] == label]
        require(len(steps) == 1 and steps[0]['status'] == 'completed' and steps[0]['conclusion'] == 'success'
                and type(steps[0]['number']) is int and steps[0]['number'] > last)
        last = steps[0]['number']
    return job


def web_job(jobs, run, *, full):
    name = 'sdk / Build and verify web' if full else WEB_JOB
    current = WEB_STEPS[2:4]
    legacy = ('Seal original Web tarball', 'Retain encrypted Web tarball')
    names = {step['name'] for job in jobs if job['name'] == name for step in job['steps']}
    direct = current[0] in names
    require(names.isdisjoint(legacy if direct else current))
    labels = current if direct else legacy
    steps = labels + ('Remove original Web tarball staging',) if full else WEB_STEPS[:2] + labels + WEB_STEPS[4:]
    return job_success(jobs, name, steps, run), direct


def original(api, name, sha):
    candidate_binding.parse_candidate(name)
    runs = recovery_state.items(api, 'actions/workflows/sdk-preview-release.yml/runs?event=push&head_sha=' + sha,
                                'workflow_runs')
    matches = [r for r in runs if r.get('head_branch') == name]
    require(len(matches) == 1)
    run = api('actions/runs/' + str(matches[0]['id']))
    require(run['id'] == matches[0]['id'] and run['run_attempt'] == 1 and run['event'] == 'push'
            and run['path'] == WORKFLOW and run['head_branch'] == name and run['head_sha'] == sha
            and run['repository']['id'] == run['head_repository']['id'] == 1306396623
            and run['status'] == 'completed')
    version_release.run_actors(api, dict(actor=run['actor']['login'], actor_id=run['actor']['id'],
                                        triggering_actor=run['triggering_actor']['login']), run)
    return run


def artifact(api, listing, name, run):
    matches = [row for row in listing if row['name'] == name]
    require(len(matches) == 1)
    meta = api('actions/artifacts/' + str(matches[0]['id']))
    source = meta['workflow_run']
    require(meta['id'] == matches[0]['id'] and meta['name'] == name and meta['expired'] is False
            and source['id'] == run['id'] and source['head_sha'] == run['head_sha']
            and source['repository_id'] == source['head_repository_id'] == 1306396623
            and re.fullmatch('sha256:[0-9a-f]{64}', meta['digest']))
    return meta


def web_digest(api, job):
    notes = pagination.collect(api, f"check-runs/{job['id']}/annotations?per_page=100", annotation=True)
    prefix = 'Verified Web candidate SHA256 '
    hashes = [n['message'][len(prefix):] for n in notes if n.get('message','').startswith(prefix)]
    require(len(hashes) == 1 and re.fullmatch('[0-9a-f]{64}',hashes[0]))
    return hashes[0]


def inspect(api, download, name, sha, *, promotion=None, verify_packet=None, notes=None):
    scope, version, _ = candidate_binding.parse_candidate(name)
    candidate_refs.selected(api, name, sha, promotion)
    require(trusted_run.ancestor(api, sha, api('branches/main')['commit']['sha']))
    run = original(api, name, sha)
    require(run['conclusion'] == 'success')
    number, attempt = run['id'], run['run_attempt']
    jobs = recovery_state.items(api, f'actions/runs/{number}/attempts/{attempt}/jobs', 'jobs')
    job_success(jobs, 'Require verified candidate', ['Check candidate result'], run)
    listing = recovery_state.items(api, f'actions/runs/{number}/artifacts', 'artifacts')
    meta = artifact(api, listing, batch_manifest.artifact_name(attempt), run)
    raw = download(meta['id'])
    require(len(raw) < 1024**2 and 'sha256:' + hashlib.sha256(raw).hexdigest() == meta['digest'])
    with zipfile.ZipFile(io.BytesIO(raw)) as archive:
        entries = archive.infolist()
        require(len(entries) == 1 and entries[0].filename == batch_manifest.NAME and not entries[0].is_dir()
                and not stat.S_ISLNK(entries[0].external_attr >> 16) and entries[0].file_size <= 65536)
        data = archive.read(entries[0])
    value = candidate_binding.Binding(name, scope, version, sha, number, attempt, run['run_number'],
                                      hashlib.sha256(data).hexdigest())
    require(promotion is None or promotion == value)
    if scope == 'full':
        candidate_evidence.verify_jobs(value, run, jobs, len(jobs))
        web, direct = web_job(jobs, run, full=True)
        job_success(jobs, 'sdk / Verify same-run release evidence (shadow)',
                    ['Verify same-run results without publication credentials'], run)
        job_success(jobs, 'sdk / auto-ready', [], run)
        job_success(jobs, 'sdk / auto-release-sentinel', ['Require verified production and cleanup'], run)
        npm_digest = web_digest(api, web)
        roles = ('web', 'windows', 'apple', 'metadata', 'protocol', 'npm')
    else:
        job_success(jobs, 'web-candidate / Admit Web candidate', ['Verify Web candidate'], run)
        job_success(jobs, 'web-candidate / semantic / semantic-codec / hosted-linux',
                    ['Verify descriptors, codec, CTest and differential evidence'], run)
        web, direct = web_job(jobs, run, full=False)
        require(not any(j['name'].startswith('sdk / ') and j['conclusion'] != 'skipped' for j in jobs))
        roles = ('npm',)
    files = candidate_evidence.verify_manifest(value, data, candidate_evidence.expected_assets(value))
    if notes is not None:
        import json
        require(direct and json.loads(data).get('changelist') == notes)
    packets = {}
    for role in roles:
        item = artifact(api, listing, f'axiom-{number}-{attempt}-{role}', run)
        packets[role] = str(item['id']) + ':' + item['digest'][7:]
        if verify_packet is not None:
            if not direct:
                verify_packet(item)
                continue
            from tools.release import approved_artifact, candidate, candidate_npm, protocol_packet
            if role == 'protocol':
                producer, = (job for job in jobs if job['name'] == 'sdk / protocol-candidate')
                digests, receipt = protocol_packet.receipt(api, producer)
                require(receipt == packets[role])
            elif role == 'npm' and scope == 'full':
                digests = {f'mostorm-axiom-{version}.tgz': npm_digest}
            else:
                digests = {key: files[key] for key in approved_artifact.filenames(role, version)}
            expected = candidate_npm.context(name,sha,number,value.build,attempt,digests)
            if role != 'npm':
                expected.update(role=role, contract=candidate.contract(role))
            verify_packet(item, expected)
    return value, files, packets
