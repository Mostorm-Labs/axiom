"""Join the parallel Web producer at the first Mac consumer, using read-only Actions APIs."""
import hashlib
import email.utils
import http.client
import urllib.error
import tempfile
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


def fetch(path, *, sleep=time.sleep):
    # Read-only requests, no nested action retries. Never retry validation.
    for delay in (10, 30, 90, None):
        try:
            return read_once(path)
        except urllib.error.HTTPError as error:
            retry = error.headers.get("Retry-After")
            if delay is None or error.code not in (408, 429, 500, 502, 503, 504):
                raise
            if retry:
                wait = int(retry) if retry.isdecimal() else (
                    email.utils.parsedate_to_datetime(retry).timestamp() - time.time())
                if wait > 90:
                    raise
                delay = max(delay, wait)
        except urllib.error.URLError as error:
            if delay is None or not isinstance(error.reason, (TimeoutError, ConnectionError)):
                raise
        except (TimeoutError, ConnectionError, http.client.IncompleteRead):
            if delay is None:
                raise
        sleep(delay)


def read_once(path):
    # Don't forward the Actions token on the artifact redirect to storage.
    request = urllib.request.Request('https://api.github.com/repos/' + os.environ['GITHUB_REPOSITORY'] +
                                     ('/' if path.startswith('git/ref/') else '/actions/') + path)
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


def producer(get, run, attempt, head, runner):
    # The existing capacity controller may retry *only* an unassigned Mac.
    # GitHub copies successful jobs into the retry with a NEW job id and
    # run_attempt, but the original runner, timestamps and steps. Only follow
    # a completed-before-created copy through a chain of unassigned Macs.
    copied = None
    job_ids = []
    for number in range(attempt, max(0, attempt - 3), -1):
        page = get(f'runs/{run}/attempts/{number}/jobs?per_page=100')
        jobs = page['jobs']
        if len(jobs) != page['total_count'] or any(
                str(j['run_id']) != run or j['run_attempt'] != number or j['head_sha'] != head for j in jobs):
            raise ValueError('Truncated or unrelated workflow jobs')
        mac = unique(jobs, MAC)
        if not mac:
            raise ValueError('Missing hosted Mac')
        if number == attempt:
            # A workflow-level "queued" can coexist with running jobs. An
            # active sibling is not proof that this consumer is still live.
            if (mac['status'] != 'in_progress' or mac['conclusion'] is not None
                    or not mac['started_at'] or mac['completed_at'] is not None
                    or mac['id'] <= 0 or mac['runner_id'] <= 0 or not runner
                    or mac['runner_name'] != runner or mac['labels'] != ['macos-15']):
                raise ValueError('No live hosted Mac for this attempt and runner')
            job_ids.extend((mac['id'], mac['runner_id']))
        if number < attempt and (mac['conclusion'] != 'cancelled' or mac['steps'] or mac['runner_id'] != 0
                                 or mac['labels'] != ['macos-15'] or mac.get('runner_name')
                                 or mac.get('runner_group_id') or mac.get('runner_group_name')):
            raise ValueError('Not an unassigned Mac capacity retry')
        web = unique(jobs, WEB)
        if not web:
            raise ValueError('Missing Web producer')
        job_ids.append(web['id'])
        if web['id'] <= 0 or web['id'] == mac['id']:
            raise ValueError('Invalid Web producer id')
        if web['conclusion'] is None and web['status'] in (
                'queued', 'in_progress', 'waiting', 'pending', 'requested'):
            return None, tuple(job_ids), None
        if web['status'] != 'completed' or web['conclusion'] != 'success':
            raise ValueError('Web producer did not succeed')
        signature = (web['runner_id'], web['started_at'], web['completed_at'], web['steps'])
        if not all(signature) or (copied and signature != copied):
            raise ValueError('Unverified carried Web producer')
        if web['created_at'] <= web['completed_at']:
            return number, tuple(job_ids), signature
        copied = signature
    raise ValueError('Missing Web producer')


def artifact(get, run, number, head, merge, tree):
    page = get(f'runs/{run}/artifacts?per_page=100')
    if len(page['artifacts']) != page['total_count']:
        raise ValueError('Truncated Web artifact inventory')
    prefix = f'ci-sdk-web-mcp-{run}-{number}-'
    candidates = [x for x in page['artifacts'] if x['name'].startswith(prefix)]
    if not candidates:
        return None
    item, = candidates
    digest = item['name'].removeprefix(f'{prefix}{merge}-{tree}-')
    if (not re.fullmatch('[0-9a-f]{64}', digest) or item['expired'] or item['id'] <= 0
            or str(item['workflow_run']['id']) != run or item['workflow_run']['head_sha'] != head
            or not 0 < item['size_in_bytes'] <= LIMIT):
        raise ValueError('Invalid Web artifact identity')
    return item['id'], item['size_in_bytes'], item['digest'], digest


def join(get, run, attempt, head, merge, tree, dest, *, runner, ref,
         timeout=900, clock=time.monotonic, sleep=time.sleep):
    deadline = clock() + timeout
    if not re.fullmatch(r'refs/pull/[1-9][0-9]*/merge', ref):
        raise ValueError('Not a pull request merge ref')

    def require_current_refs():
        # A run keeps its original head_sha even after a synchronize event.
        for name, expected in (('head', head), ('merge', merge)):
            path = ref.rsplit('/', 1)[0] + '/' + name
            tip = get('git/ref/' + path.removeprefix('refs/'))
            if tip['ref'] != path or tip['object']['type'] != 'commit' or tip['object']['sha'] != expected:
                raise ValueError('Superseded PR ' + name)

    def require_current_run():
        current = get(f'runs/{run}')
        if (str(current['id']) != run or current['run_attempt'] != attempt or current['head_sha'] != head
                or current['status'] not in ('in_progress', 'queued') or current['event'] != 'pull_request'
                or current['path'] != '.github/workflows/pr-gate.yml' or current['conclusion'] is not None):
            raise ValueError(f"Cancelled or superseded workflow: status={current['status']}, "
                             f"conclusion={current['conclusion']}, attempt={current['run_attempt']}")
        return current['status']

    bound = None
    while clock() < deadline:
        status = require_current_run()
        require_current_refs()
        source = producer(get, run, attempt, head, runner)
        number, jobs, _ = source
        # Keep the current Mac, runner and Web job pinned while the producer
        # finishes. Prior attempts may only be discovered after it completes.
        if bound and jobs[:3] != bound:
            raise ValueError('Jobs changed while waiting for Web')
        bound = jobs[:3]
        print(f'Web join: workflow={status}, attempt={attempt}, active Mac={jobs[0]}, '
              f'producer={jobs[2]} ({"successful" if number else "pending"})', flush=True)
        if number:
            item = artifact(get, run, number, head, merge, tree)
            if item:
                break
        sleep(min(15, max(0, deadline - clock())))
    else:
        raise TimeoutError('No successful matching Web artifact before the consumer deadline')
    ident, size, checksum, digest = item
    raw = get(f'artifacts/{ident}/zip')
    outer = hashlib.sha256(raw).hexdigest()
    if checksum != 'sha256:' + outer or len(raw) != size:
        raise ValueError('Corrupt Web artifact')
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        asset, = z.infolist()
        if asset.filename != 'axiom-sdk-js.zip' or not 0 < asset.file_size <= LIMIT:
            raise ValueError('Unexpected Web artifact contents')
        data = z.read(asset)
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError('Wrong Web SDK digest')
    if artifact(get, run, number, head, merge, tree) != item:
        raise ValueError('Web artifact changed during download')
    require_current_refs()
    if producer(get, run, attempt, head, runner) != source:
        raise ValueError('Web producer or Mac changed during download')
    final = require_current_run()
    if clock() >= deadline:
        raise TimeoutError('Web handoff deadline exceeded')
    print(f'Web join: workflow={final}, live Mac and Web artifact {ident} revalidated', flush=True)
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        stage = Path(tmp) / "verified"
        stage.mkdir()
        (stage / asset.filename).write_bytes(data)
        if dest.exists() or dest.is_symlink():
            raise FileExistsError(dest)
        stage.rename(dest)
    return f'{run}:{merge}:{number}:{digest}', f'{ident}:{outer}:{tree}'


if __name__ == '__main__':
    sha, tree = subprocess.check_output(['git', 'rev-parse', 'HEAD', 'HEAD^{tree}'], text=True).split()
    if sha != os.environ['GITHUB_SHA']:
        raise SystemExit('Wrong Mac checkout')
    receipt, identity = join(fetch, os.environ['GITHUB_RUN_ID'], int(os.environ['GITHUB_RUN_ATTEMPT']),
                             os.environ['PR_HEAD'], sha, tree, Path('out/mcp-sdk'),
                             runner=os.environ['RUNNER_NAME'], ref=os.environ['GITHUB_REF'])
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        print('web=' + receipt, file=output)
        print('artifact=' + identity, file=output)
