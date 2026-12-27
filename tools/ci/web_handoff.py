"""Join the parallel Web producer at the first Mac consumer, using read-only Actions APIs."""
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import time
import urllib.request
import zipfile

WEB = 'sdk / SDK web'
MAC = 'headless / Hosted Mac verification'
LIMIT = 512 * 1024 * 1024


def fetch(path):
    # Don't forward the Actions token on the artifact redirect to storage.
    request = urllib.request.Request('https://api.github.com/repos/' + os.environ['GITHUB_REPOSITORY'] +
                                     '/actions/' + path)
    request.add_unredirected_header('Authorization', 'Bearer ' + os.environ['GH_TOKEN'])
    with urllib.request.urlopen(request, timeout=45) as response:
        data = response.read(LIMIT + 1 if path.endswith('/zip') else 8 * 1024 * 1024)
    if len(data) > LIMIT:
        raise ValueError('Oversize artifact')
    return data if path.endswith('/zip') else json.loads(data)


def unique(items, name):
    matches = [j for j in items if j['name'] == name]
    if len(matches) > 1:
        raise ValueError('Ambiguous job: ' + name)
    return matches[0] if matches else None


def producer(get, run, attempt, head):
    # The existing capacity controller may retry *only* an unassigned Mac.
    # GitHub copies successful jobs into the retry with a NEW job id and
    # run_attempt, but the original runner, timestamps and steps. Only follow
    # a completed-before-created copy through a chain of unassigned Macs.
    copied = None
    for number in range(attempt, max(0, attempt - 3), -1):
        page = get(f'runs/{run}/attempts/{number}/jobs?per_page=100')
        jobs = page['jobs']
        if len(jobs) != page['total_count'] or any(
                str(j['run_id']) != run or j['run_attempt'] != number or j['head_sha'] != head for j in jobs):
            raise ValueError('Truncated or unrelated workflow jobs')
        mac = unique(jobs, MAC)
        if not mac:
            raise ValueError('Missing hosted Mac')
        if number < attempt and (mac['conclusion'] != 'cancelled' or mac['steps'] or mac['runner_id'] != 0
                                 or mac['labels'] != ['macos-15'] or mac.get('runner_name')
                                 or mac.get('runner_group_id') or mac.get('runner_group_name')):
            raise ValueError('Not an unassigned Mac capacity retry')
        web = unique(jobs, WEB)
        if not web:
            raise ValueError('Missing Web producer')
        if web['status'] != 'completed':
            return None
        if web['conclusion'] != 'success':
            raise ValueError('Web producer did not succeed')
        signature = (web['runner_id'], web['started_at'], web['completed_at'], web['steps'])
        if not all(signature) or (copied and signature != copied):
            raise ValueError('Unverified carried Web producer')
        if web['created_at'] <= web['completed_at']:
            return number
        copied = signature
    raise ValueError('Missing Web producer')


def join(get, run, attempt, head, merge, tree, dest, *, timeout=900, clock=time.monotonic, sleep=time.sleep):
    deadline = clock() + timeout

    def require_current_run():
        current = get(f'runs/{run}')
        if (str(current['id']) != run or current['run_attempt'] != attempt or current['head_sha'] != head
                or current['status'] != 'in_progress' or current['event'] != 'pull_request'
                or current['path'] != '.github/workflows/pr-gate.yml' or current['conclusion'] is not None):
            raise ValueError('Cancelled or superseded workflow')

    while clock() < deadline:
        require_current_run()
        number = producer(get, run, attempt, head)
        if number:
            page = get(f'runs/{run}/artifacts?per_page=100')
            if len(page['artifacts']) != page['total_count']:
                raise ValueError('Truncated Web artifact inventory')
            prefix = f'ci-sdk-web-mcp-{run}-{number}-{merge}-{tree}-'
            candidates = [x for x in page['artifacts'] if x['name'].startswith(prefix)]
            if candidates:
                item, = candidates
                break
        sleep(min(15, max(0, deadline - clock())))
    else:
        raise TimeoutError('No successful matching Web artifact before the consumer deadline')
    digest = item['name'][len(prefix):]
    if (not re.fullmatch('[0-9a-f]{64}', digest) or item['expired'] or item['id'] <= 0
            or str(item['workflow_run']['id']) != run or item['workflow_run']['head_sha'] != head
            or not 0 < item['size_in_bytes'] <= LIMIT):
        raise ValueError('Invalid Web artifact identity')
    raw = get(f"artifacts/{item['id']}/zip")
    outer = hashlib.sha256(raw).hexdigest()
    if item['digest'] != 'sha256:' + outer or len(raw) != item['size_in_bytes']:
        raise ValueError('Corrupt Web artifact')
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        asset, = z.infolist()
        if asset.filename != 'axiom-sdk-js.zip' or not 0 < asset.file_size <= LIMIT:
            raise ValueError('Unexpected Web artifact contents')
        data = z.read(asset)
    require_current_run()
    if hashlib.sha256(data).hexdigest() != digest or clock() >= deadline:
        raise ValueError('Wrong Web SDK digest or deadline exceeded')
    dest.mkdir(parents=True, exist_ok=False)
    (dest / asset.filename).write_bytes(data)
    return f'{run}:{merge}:{number}:{digest}', f"{item['id']}:{outer}:{tree}"


if __name__ == '__main__':
    sha, tree = subprocess.check_output(['git', 'rev-parse', 'HEAD', 'HEAD^{tree}'], text=True).split()
    if sha != os.environ['GITHUB_SHA']:
        raise SystemExit('Wrong Mac checkout')
    receipt, identity = join(fetch, os.environ['GITHUB_RUN_ID'], int(os.environ['GITHUB_RUN_ATTEMPT']),
                             os.environ['PR_HEAD'], sha, tree, Path('out/mcp-sdk'))
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        print('web=' + receipt, file=output)
        print('artifact=' + identity, file=output)
