"""One notice after the verified Build 241 recovery. No registry or release writes."""
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.release import wecom_release as wecom

WORKFLOW = 'sdk-notify-241.yml'
BASE = '1231d05e62471fea34010190019880ca86eebd8f'
RECOVERY = 51931459527
# Pin the eleven public (id, name, size, digest) tuples and original full-channel
# Markdown including the previous stable comparison, source and Build 241 run.
ASSETS = '15383e5c3a14bbc7e2ff20763534e297fabe3ec13dbff2bf30156f80521e37e2'
MESSAGE = '37a7ae2ed546acebc73f565bece97e480131c7d85b54eac47713319e0f6f5ad6'


def require(value):
    if not value:
        raise ValueError('Build 241 notification check failed')


def scope(env):
    expected = dict(GITHUB_REPOSITORY=wecom.REPO, GITHUB_REPOSITORY_ID='1306396623',
                    GITHUB_WORKFLOW_REF=f'{wecom.REPO}/.github/workflows/{WORKFLOW}@refs/heads/main',
                    GITHUB_REF='refs/heads/main', GITHUB_EVENT_NAME='workflow_dispatch',
                    GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429', GITHUB_TRIGGERING_ACTOR='luckievan',
                    GITHUB_RUN_NUMBER='1', GITHUB_RUN_ATTEMPT='1', GITHUB_JOB='notify',
                    RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Linux', RUNNER_ARCH='X64')
    require(all(env.get(k) == v for k, v in expected.items())
            and re.fullmatch('[1-9][0-9]*', env['GITHUB_RUN_ID'])
            and wecom.exact_revision(env['GITHUB_SHA']) == env['GITHUB_WORKFLOW_SHA'])


def api(path):
    return wecom.gh_json('api', f'repos/{wecom.REPO}/{path}')


def rows(page, key, count):
    items = page[key]
    require(page['total_count'] == len(items) == len({item['id'] for item in items}) == count)
    return items


def reviewed(env):
    from tools.release.registry_receipt import tested
    require(wecom.git('rev-parse', 'HEAD') == env['GITHUB_SHA'] and wecom.git('rev-parse', 'HEAD^1') == BASE
            and re.fullmatch('[1-9][0-9]*', env['GATE_RUN']))
    gate = int(env['GATE_RUN'])
    tested(env['GITHUB_SHA'], wecom.exact_revision(env['TESTED_MERGE']), gate)
    jobs = api(f'actions/runs/{gate}/jobs?per_page=100')
    check, = [j for j in jobs['jobs'] if j['name'] == 'pr-gate']
    require(len(jobs['jobs']) == jobs['total_count'] and check['head_sha'] == wecom.git('rev-parse', 'HEAD^2')
            and check['runner_id'] > 0 and check['conclusion'] == 'success'
            and any(s['name'] == 'Validate selected jobs' and s['conclusion'] == 'success' for s in check['steps']))


def unsent(jobs, expected):
    notice, = [j for j in jobs if j['name'].split(' / ')[-1] == 'Notify WeCom of the SDK publication']
    require(notice['id'] == expected and notice['status'] == 'completed'
            and notice['conclusion'] == 'skipped' and notice['steps'] == []
            and not any(s['name'] == 'Send WeCom notification' for j in jobs for s in j['steps']))


def delivery():
    from tools.release import recover_241 as original
    push = api(f'actions/runs/{original.RUN}/jobs?filter=all&per_page=100')
    original.verify_run(api(f'actions/runs/{original.RUN}'), push)
    unsent(push['jobs'], 160531864268)

    run = api(f'actions/runs/{RECOVERY}')
    require(run['id'] == RECOVERY and run['run_number'] == 242 and run['run_attempt'] == 1
            and run['repository']['id'] == run['head_repository']['id'] == 1306396623
            and run['event'] == 'workflow_dispatch' and run['path'] == '.github/workflows/sdk-preview-release.yml'
            and run['actor']['login'] == run['triggering_actor']['login'] == 'luckievan'
            and run['head_branch'] == original.TAG and run['head_sha'] == original.SHA
            and run['status'] == 'completed' and run['conclusion'] == 'success')
    control, = [w for w in run['referenced_workflows']
                if w['path'] == wecom.REPO + '/.github/workflows/sdk-execute.yml@main']
    require(control['ref'] == 'refs/heads/main' and control['sha'] == BASE)
    jobs = rows(api(f'actions/runs/{RECOVERY}/jobs?filter=all&per_page=100'), 'jobs', 27)
    unsent(jobs, 160561294842)
    job, = [j for j in jobs if j['name'] == 'sdk / recover-241']
    require(job['id'] == 160561287046 and job['run_id'] == RECOVERY and job['head_sha'] == original.SHA
            and job['run_attempt'] == 1 and job['runner_id'] > 0 and job['runner_group_name'] == 'GitHub Actions'
            and job['status'] == 'completed' and job['conclusion'] == 'success'
            and all(s['conclusion'] == 'success' for s in job['steps'])
            and {s['number'] for s in job['steps']} >= set(range(1, 16))
            and any(s['number'] == 14 and s['name'] == 'Verify Web and deliver only missing members with exact readback'
                    for s in job['steps']))


def announcement():
    from tools.release import recover_241 as original
    ref = api('git/ref/tags/' + original.TAG)
    require(ref['ref'] == original.REF and ref['object']['type'] == 'tag' and ref['object']['sha'] == original.OBJECT
            and wecom.git('rev-parse', original.REF) == original.OBJECT and wecom.tag_revision(original.TAG) == original.SHA)
    release = api('releases/tags/' + original.TAG)
    assets = sorted((a['id'], a['name'], a['size'], a['digest']) for a in release['assets'] if a['state'] == 'uploaded')
    require(release['id'] == original.RELEASE and wecom.stable_version(release) == '2.10.8.241'
            and len(assets) == len(release['assets']) == 11
            and hashlib.sha256(original.canonical(assets)).hexdigest() == ASSETS)
    raw = subprocess.check_output(['gh', 'release', 'download', original.TAG, '--repo', wecom.REPO,
                                   '--pattern', 'release.json', '--output', '-'])
    hashes = {name: digest.removeprefix('sha256:') for _, name, _, digest in assets}
    require(hashlib.sha256(raw).hexdigest() == hashes['release.json']
            and json.loads(raw)['assets'] == {n: h for n, h in hashes.items() if n.endswith('.zip')})
    # Do not use the recovery or notification workflow's run number in this template.
    body = wecom.release_message(dict(CHANNEL='full', GITHUB_SHA=original.SHA, GITHUB_REF_NAME=original.TAG,
                                      GITHUB_RUN_ID=str(original.RUN), GITHUB_RUN_NUMBER=str(original.BUILD))).encode()
    require(hashlib.sha256(body).hexdigest() == MESSAGE)
    return body


def unique(env):
    releases = rows(api('actions/runs?branch=v2.10.8&per_page=100'), 'workflow_runs', 2)
    require({r['id'] for r in releases} == {51917728750, RECOVERY}
            and all(r['status'] == 'completed' and r['run_attempt'] == 1 for r in releases))
    run, = rows(api(f'actions/workflows/{WORKFLOW}/runs?per_page=100'), 'workflow_runs', 1)
    require(str(run['id']) == env['GITHUB_RUN_ID'] and run['run_number'] == run['run_attempt'] == 1
            and run['repository']['id'] == run['head_repository']['id'] == 1306396623
            and run['path'] == '.github/workflows/' + WORKFLOW and run['event'] == 'workflow_dispatch'
            and run['actor']['id'] == run['triggering_actor']['id'] == 136231429
            and run['status'] == 'in_progress' and run['head_branch'] == 'main'
            and run['head_sha'] == env['GITHUB_SHA'] == api('branches/main')['commit']['sha'])


def execute(mode, env):
    scope(env)
    ticket = Path(env['RUNNER_TEMP']) / ('wecom-241-' + env['GITHUB_RUN_ID'])
    if mode == 'prepare':
        reviewed(env)
        body = announcement()
        delivery()
        unique(env)
        with ticket.open('xb') as stream:
            stream.write(body)
        return
    require(mode == 'send' and ticket.is_file() and not ticket.is_symlink())
    body = ticket.read_bytes()
    ticket.unlink()  # Consume before the only POST, even if the response is lost.
    require(hashlib.sha256(body).hexdigest() == MESSAGE and 0 < len(body) <= wecom.MAX_MARKDOWN_BYTES)
    wecom.send_message(env['WECOM_ROBOTS_KEY'].strip(), body.decode())
    print('WeCom accepted SDK 2.10.8.241 errcode=0 at', datetime.now(timezone.utc).isoformat())


def main(mode, env):
    try:
        execute(mode, env)
    except Exception:
        # Never include exception text, response bodies, request URLs or key material.
        print('Build 241 notice stopped. Verify delivery before any further action. Do not retry.', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1], os.environ))
