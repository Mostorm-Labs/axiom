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


def producer(get, run, attempt, head, runner, *, proxy=None):
    # The existing capacity controller may retry *only* an unassigned Mac.
    # GitHub copies successful jobs into the retry with a NEW job id and
    # run_attempt, but the original runner, timestamps and steps. Only follow
    # a completed-before-created copy through a chain of unassigned Macs.
    copied = None
    job_ids = []
    # The live run bounds the search, not the automatic retry budget.
    # A manual Mac retry can carry the same Web build beyond attempt three.
    for number in range(attempt, 0, -1):
        page = get(f'runs/{run}/attempts/{number}/jobs?per_page=100')
        jobs = page['jobs']
        if len(jobs) != page['total_count'] or any(
                str(j['run_id']) != run or j['run_attempt'] != number or j['head_sha'] != head for j in jobs):
            raise ValueError('Truncated or unrelated workflow jobs')
        if proxy:
            other = unique(jobs, MAC)
            if attempt != 1 or (other and (other.get('runner_id') or other.get('steps')
                    or other.get('runner_name') or other['status'] == 'in_progress'
                    or other['conclusion'] not in (None, 'skipped'))):
                raise ValueError('Conflicting hosted consumer')
            mac = unique(jobs, proxy[1])
            if not mac or mac['id'] != proxy[0] or not mac['name'].startswith('headless / Apple request bundle '):
                raise ValueError('Missing reviewed proxy')
        else:
            mac = unique(jobs, MAC)
        if not mac:
            raise ValueError('Missing hosted Mac')
        if number == attempt:
            # A workflow-level "queued" can coexist with running jobs. An
            # active sibling is not proof that this consumer is still live.
            if (mac['status'] != 'in_progress' or mac['conclusion'] is not None
                    or not mac['started_at'] or mac['completed_at'] is not None
                    or mac['id'] <= 0 or mac['runner_id'] <= 0 or not runner
                    or (not proxy and mac['runner_name'] != runner)
                    or mac['labels'] != (['ubuntu-24.04'] if proxy else ['macos-15'])):
                raise ValueError('No live hosted Mac for this attempt and runner')
            job_ids.extend((mac['id'], mac['runner_id']))
        if number < attempt and (mac['conclusion'] != 'cancelled' or mac['steps'] or mac['runner_id'] != 0
                                 or mac['labels'] != ['macos-15'] or mac.get('runner_name')
                                 or mac.get('runner_group_id') or mac.get('runner_group_name')):
            raise ValueError('Not an unassigned Mac capacity retry')
        web = unique(jobs, WEB)
        if not web or web['labels'] != ['ubuntu-24.04']:
            raise ValueError('Missing or wrong-platform Web producer')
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


FONT = Path('assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf')


def compact_export(data, font):
    # This is an opaque byte delta, never a project codec. An edited or
    # subsetted font stays inline. No paths or commands are accepted as data.
    offset = data.find(font) if font else -1
    body = data if offset < 0 else data[:offset] + data[offset + len(font):]
    return hashlib.sha256(data).digest() + offset.to_bytes(4, 'big', signed=True) + body


def restore_export(packet, font):
    offset = int.from_bytes(packet[32:36], 'big', signed=True)
    body = packet[36:]
    if len(packet) <= 36 or offset < -1 or offset > len(body):
        raise ValueError('Invalid browser export offset')
    data = body if offset < 0 else body[:offset] + font + body[offset:]
    if hashlib.sha256(data).digest() != packet[:32] or data[4:8] != b'AXMB':
        raise ValueError('Incorrect reconstructed project')
    return data


def browser_copy(get, run, number, head, merge, tree, sdk):
    path = f'runs/{run}/artifacts?per_page=100'
    prefix = f'browser-{run}-{number}-'

    def current():
        page = get(path)
        if page['total_count'] != len(page['artifacts']):
            raise ValueError('Incomplete Demo inventory')
        item, = [x for x in page['artifacts'] if x['name'].startswith(prefix)]
        digest = item['name'].removeprefix(f'{prefix}{merge}-{tree}-{sdk}-')
        if (item['expired'] or item['id'] <= 0 or str(item['workflow_run']['id']) != run
                or item['workflow_run']['head_sha'] != head or not re.fullmatch('[a-f0-9]{64}', digest)
                or not 0 < item['size_in_bytes'] < LIMIT):
            raise ValueError('Incorrect Demo provenance')
        return item['id'], item['size_in_bytes'], item['digest'], digest

    before = current()
    ident, size, outer, inner = before
    raw = get(f'artifacts/{ident}/zip')
    if len(raw) != size or 'sha256:' + hashlib.sha256(raw).hexdigest() != outer:
        raise ValueError('Damaged Demo archive')
    with zipfile.ZipFile(io.BytesIO(raw)) as archive:
        entry, = archive.infolist()
        if entry.filename != 'browser.packet' or not 20 < entry.file_size <= 64 * 1024 * 1024:
            raise ValueError('Unexpected Demo packet')
        data = archive.read(entry)
    if current() != before or hashlib.sha256(data).hexdigest() != inner:
        raise ValueError('Changed browser export')
    print(f'Demo handoff {ident} outer={outer} inner={inner} bytes={len(data)}', flush=True)
    return restore_export(data, FONT.read_bytes())


def w5_browser_copy(get, run, number, head, merge, tree, sdk):
    path = f'runs/{run}/artifacts?per_page=100'
    prefix = f'w5-browser-in-{run}-{number}-'

    def current():
        page = get(path)
        if page['total_count'] != len(page['artifacts']):
            raise ValueError('Incomplete w5-browser inventory')
        item, = [x for x in page['artifacts'] if x['name'].startswith(prefix)]
        digest = item['name'].removeprefix(f'{prefix}{merge}-{tree}-{sdk}-')
        if (item['expired'] or item['id'] <= 0 or str(item['workflow_run']['id']) != run
                or item['workflow_run']['head_sha'] != head or not re.fullmatch('[a-f0-9]{64}', digest)
                or not 0 < item['size_in_bytes'] <= 8 * 1024 * 1024):
            raise ValueError('Incorrect w5-browser provenance')
        return item['id'], item['size_in_bytes'], item['digest'], digest

    before = current()
    ident, size, outer, inner = before
    raw = get(f'artifacts/{ident}/zip')
    if len(raw) != size or 'sha256:' + hashlib.sha256(raw).hexdigest() != outer:
        raise ValueError('Damaged w5-browser archive')
    with zipfile.ZipFile(io.BytesIO(raw)) as archive:
        entry, = archive.infolist()
        if entry.filename != 'w5-browser-in.json' or not 20 < entry.file_size <= 8 * 1024 * 1024:
            raise ValueError('Unexpected w5-browser packet')
        data = archive.read(entry)
    if current() != before or hashlib.sha256(data).hexdigest() != inner:
        raise ValueError('Changed w5-browser capture')
    print(f'w5-browser handoff {ident} outer={outer} inner={inner} bytes={len(data)}', flush=True)
    return data, f'{ident}:{outer}:{inner}'


def join(get, run, attempt, head, merge, tree, dest, *, runner, ref,
         timeout=900, clock=time.monotonic, sleep=time.sleep, portable=False, project=False, w5_browser=False, proxy=None):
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
        source = producer(get, run, attempt, head, runner, proxy=proxy)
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
    if portable:
        step, = [s for s in source[2][-1] if s['name'] == 'Linux installed Web checks']
        if step['conclusion'] != 'success':
            raise ValueError('Missing Linux consumer')
    copy = browser_copy(get, run, number, head, merge, tree, digest) if project else None
    browser_in = w5_browser_copy(get, run, number, head, merge, tree, digest) if w5_browser else None
    if artifact(get, run, number, head, merge, tree) != item:
        raise ValueError('Web artifact changed during download')
    require_current_refs()
    if producer(get, run, attempt, head, runner, proxy=proxy) != source:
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
        if copy:
            (stage / 'browser.axiom').write_bytes(copy)
        if browser_in:
            (stage / 'w5-browser-in.json').write_bytes(browser_in[0])
        if dest.exists() or dest.is_symlink():
            raise FileExistsError(dest)
        stage.rename(dest)
    result = (f'{run}:{merge}:{number}:{digest}', f'{ident}:{outer}:{tree}')
    return (*result, browser_in[1]) if browser_in else result


if __name__ == '__main__':
    sha, tree = subprocess.check_output(['git', 'rev-parse', 'HEAD', 'HEAD^{tree}'], text=True).split()
    if sha != os.environ['GITHUB_SHA']:
        raise SystemExit('Wrong Mac checkout')
    receipt, identity = join(fetch, os.environ['GITHUB_RUN_ID'], int(os.environ['GITHUB_RUN_ATTEMPT']),
                             os.environ['PR_HEAD'], sha, tree, Path('out/mcp-sdk'),
                             runner=os.environ['RUNNER_NAME'], ref=os.environ['GITHUB_REF'], portable=True,
                             project='project-roundtrip' in json.loads(os.environ['PR_TARGETS']))
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        print('portable=' + receipt, file=output)
        print('web=' + receipt, file=output)
        print('artifact=' + identity, file=output)
