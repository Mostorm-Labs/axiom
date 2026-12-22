"""One positive grant per target. Before it, any uncertainty routes to hosted.
After it, even a lost runner fails the build rather than replacing its result.
"""
from concurrent.futures import ThreadPoolExecutor
import http.client
import json
import os
from pathlib import Path
import sys
import time
import urllib.error
import urllib.request

REPO = 'Mostorm-Labs/axiom'
WORKFLOW = 'sdk-local.yml'
TARGETS = {
    'windows': (463, 'windows-ci-02', 'nearcast-tx-release-service'),
    'windows-x64': (464, 'windows-ci-01', 'windows-build-signing'),
    'macos-arm64': (490, 'mac-ci-arm64-02', 'default'),
}


def api(path, body=None):
    request = urllib.request.Request(
        f'https://api.github.com/repos/{REPO}/actions/{path}',
        data=None if body is None else json.dumps(body).encode(),
        headers={'Accept': 'application/vnd.github+json', 'Content-Type': 'application/json',
                 'X-GitHub-Api-Version': '2026-03-10'})
    request.add_unredirected_header('Authorization', 'Bearer ' + os.environ['GH_TOKEN'])
    with urllib.request.urlopen(request, timeout=8) as response:
        return json.loads(response.read() or b'{}')


def jobs(run):
    return api(f'runs/{run}/jobs?per_page=100')['jobs']


def assigned(job, target, sha):
    return (job['runner_id'], job['runner_name'], str(job['runner_group_name']).casefold()) == TARGETS[target] and (
        job['head_sha'] == sha and job['run_attempt'] == 1 and job['name'] == 'Local ' + target)


def ready(job, target, sha):
    return (job['status'] == 'in_progress' and assigned(job, target, sha)
            and any(step['name'] == 'Wait for grant' and step['status'] == 'in_progress'
                    for step in job['steps']))


def route(target):
    sha = os.environ['GITHUB_SHA']
    parent = os.environ['GITHUB_RUN_ID']
    build = os.environ['AXIOM_BUILD_NUMBER']
    deadline = time.monotonic() + 120
    run = None
    try:
        response = api(f'workflows/{WORKFLOW}/dispatches', {
            'ref': 'main', 'inputs': dict(target=target, parent=parent, revision=sha, build=build)})
        run = int(response['workflow_run_id'])
        print(f'{target} candidate https://github.com/{REPO}/actions/runs/{run}', flush=True)
        while time.monotonic() < deadline:
            entries = jobs(run)
            if entries:
                job, = entries
                if ready(job, target, sha) and time.monotonic() < deadline:
                    print(f"{target} accepted runner {job['runner_id']}", flush=True)
                    return str(run)
                if job['status'] == 'completed':
                    break
            time.sleep(4)
    except (OSError, http.client.HTTPException, ValueError, KeyError, TypeError) as exc:
        print(f'::warning::{target} no grant ({type(exc).__name__})')
    if run:
        try:
            api(f'runs/{run}/cancel', {})
        except (OSError, http.client.HTTPException, ValueError) as exc:
            print(f'::warning::No grant issued. Cancel {run} returned {type(exc).__name__}')
    print(f'{target} unavailable before grant, use GitHub-hosted')
    return ''


def wait(run, target):
    # The parent accepted this runner. Never turn a failed, cancelled or skipped job into a pass.
    deadline = time.monotonic() + 100 * 60
    while time.monotonic() < deadline:
        try:
            job, = jobs(int(run))
        except (OSError, http.client.HTTPException):
            time.sleep(15)
            continue
        if not assigned(job, target, os.environ['GITHUB_SHA']):
            raise RuntimeError('Local job identity changed')
        if job['status'] == 'completed':
            if job['conclusion'] != 'success' or not any(
                    s['name'] == 'Upload verified payload' and s['conclusion'] == 'success'
                    for s in job['steps']):
                raise RuntimeError(f"Local verification failed: {job['html_url']}")
            return
        time.sleep(15)
    raise TimeoutError('Local verification did not complete')


if __name__ == '__main__':
    if sys.argv[1] == 'wait':
        wait(*sys.argv[2:])
    else:
        targets = ['windows'] if sys.argv[1] == 'sdk' else ['macos-arm64','windows-x64']
        with ThreadPoolExecutor(max_workers=2) as pool:
            selected = dict(zip(targets, pool.map(route, targets)))
        with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
            for target, run in selected.items():
                print(f'{target}={run}', file=output)
        Path('grant.txt').write_text(os.environ['GITHUB_SHA'] + '\n')
