"""Mirror a verified formal release. Never run anything from the release."""
import datetime
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys

from tools.release import wecom_release as wc

FILES = tuple(f'axiom-sdk-{target}.zip' for target in (
    'android-arm64-v8a', 'android-x86_64', 'ios', 'macos', 'windows', 'js'
)) + ('release.json', 'SHA256SUMS')
ROUTE = 'Route formal notification through MosAPI'
ROOT = f'repos/{wc.REPO}/'


class DeliveryError(ValueError):
    """Only operator-safe diagnostics."""


def require(ok, message):
    if not ok:
        raise DeliveryError(message)


def api(path, body=None):
    args = ['gh', 'api', ROOT + path]
    if body is None:
        return wc.gh_json(*args[1:])
    return json.loads(subprocess.check_output(args + ['--input', '-'], input=json.dumps(body).encode()))


def pages(path):
    return [item for page in wc.gh_json('api', '--paginate', '--slurp', ROOT + path) for item in page]


def protocol_receipt(jobs, run_id, sha):
    retry = os.getenv('PROTOCOL_RECEIPT')
    if retry:
        require(not os.getenv('SOURCE_RUN') and re.fullmatch('[1-9][0-9]*', retry), 'Unexpected retry')
        path = 'actions/runs/' + retry
        run = api(path)
        require(run['id'] == int(retry) and run['run_attempt'] == 1
                and run['path'] == '.github/workflows/sdk-preview-release.yml'
                and run['repository']['full_name'] == run['head_repository']['full_name'] == wc.REPO
                and run['head_branch'] == 'main' and run['event'] == 'workflow_dispatch'
                and run['status'] == 'completed' and run['conclusion'] == 'success'
                and run['actor']['login'] == run['triggering_actor']['login'] == 'luckievan'
                and run['head_sha'] == os.environ['GITHUB_SHA']
                and any(w['path'] == wc.REPO + '/.github/workflows/sdk-execute.yml@main'
                        and w['sha'] == run['head_sha'] for w in run['referenced_workflows']),
                'Unverified Protocol recovery')
        jobs = wc.gh_json('api', '--paginate', '--slurp', ROOT + path + '/attempts/1/jobs?per_page=100')
    job, = [j for page in jobs for j in page['jobs'] if j['name'] == 'sdk / publish-protocol']
    require(job['conclusion'] == 'success' and job['run_id'] == int(retry or run_id)
            and job['head_sha'] == (run['head_sha'] if retry else sha), 'Protocol delivery incomplete')
    names = {s['name'] for s in job['steps'] if s['conclusion'] == 'success'}
    require('Publish exact verified protocol artifact' in names and
            (not retry or f'Verify Protocol source {run_id} at {sha}' in names), 'Missing Protocol evidence')


def publisher(run_id, tag, sha):
    path = f'actions/runs/{run_id}'
    run = api(path)
    require(run['path'] == '.github/workflows/sdk-preview-release.yml'
            and run['id'] == run_id and run['head_repository']['full_name'] == wc.REPO
            and run['repository']['full_name'] == wc.REPO and run['status'] == 'completed'
            and run['head_branch'] == tag and run['head_sha'] == sha
            and run['event'] == 'push' and run['run_attempt'] == 1
            and run['actor']['login'] == run['triggering_actor']['login'] == 'luckievan'
            and any(w['path'] == wc.REPO + '/.github/workflows/sdk-execute.yml@main' and w['sha'] == sha
                    for w in run.get('referenced_workflows', [])), 'Unexpected publisher')
    jobs = wc.gh_json('api', '--paginate', '--slurp', ROOT + path + '/attempts/1/jobs?per_page=100')
    published = [job for page in jobs for job in page['jobs']
                 if job['name'] == 'sdk / publish' and job['conclusion'] == 'success']
    if not published:
        return None
    job, = published
    if not any(s['name'] == ROUTE and s['conclusion'] == 'success' for s in job['steps']):
        return None
    require(any(s['name'] == 'Publish immutable release' and s['conclusion'] == 'success'
                for s in job['steps']), 'Missing formal publication')
    protocol_receipt(jobs, run_id, sha)
    return run['run_number']


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify_files(folder, release, tag, sha, build, *, verified_tag=False):
    manifest = json.loads((folder / 'release.json').read_bytes())
    identity = wc.validate_manifest(manifest)
    require(manifest['format'] == 'axiom-consumer-release-v1' and manifest['source_revision'] == sha
            and identity['buildNumber'] == build and 'v' + identity['version'] == tag
            and wc.stable_version(release) == identity['displayVersion']
            and release['tag_name'] == tag and (verified_tag or release['target_commitish'] == sha)
            and release['author']['login'] == 'github-actions[bot]', 'Release identity mismatch')
    sums = {}
    for line in (folder / 'SHA256SUMS').read_text().splitlines():
        checksum, name = line.split('  ')
        require(name not in sums and re.fullmatch('[a-f0-9]{64}', checksum), 'Invalid checksum list')
        sums[name] = checksum
    require(sums == manifest['assets'], 'Manifest and checksums disagree')
    for name in FILES:
        asset, = [a for a in release['assets'] if a['name'] == name]
        data = (folder / name).read_bytes()
        require(data and asset['state'] == 'uploaded' and asset['size'] == len(data)
                and asset['digest'] == 'sha256:' + digest(data)
                and (not name.endswith('.zip') or sums[name] == digest(data)), 'Asset mismatch: ' + name)


def require_new_tag(tag, *, legacy=True):
    require(re.fullmatch('v' + wc.SEMVER, tag) and (not legacy or tag != 'v2.10.8'), 'Expected a new formal SDK tag')


def verify(folder, tag):
    require_new_tag(tag)
    require(os.getenv('MOSAPI_ENABLED', '').lower() == 'true', 'Set MOSAPI_ENABLED=true to enable delivery')
    require(os.getenv('MOSAPI_PRODUCT_ID') == '659', 'Set MOSAPI_PRODUCT_ID to the confirmed Axiom ID 659')
    sha = wc.tag_revision(tag)
    source = os.getenv('SOURCE_RUN')
    if source:
        build = publisher(int(source), tag, sha)
        if not build:
            print('No successful MosAPI-routed publication in this run.')
            return
    release = api('releases/tags/' + tag)
    link = re.escape(wc.REPO_URL) + r'/actions/runs/([1-9][0-9]*)'
    run_id, = re.findall(link, release['body'])
    require(not source or source == run_id, 'Wrong release run')
    recovery = os.getenv('RECOVERY_246')
    if recovery:
        from tools.release import recover246
        require(not source and not os.getenv('PROTOCOL_RECEIPT') and tag == recover246.TAG
                and sha == recover246.SHA and run_id == str(recover246.RUN)
                and re.fullmatch('[1-9][0-9]*', recovery)
                and os.environ['GITHUB_EVENT_NAME'] == 'workflow_dispatch'
                and os.environ['GITHUB_ACTOR'] == os.environ['GITHUB_TRIGGERING_ACTOR'] == 'luckievan'
                and os.environ['GITHUB_RUN_ATTEMPT'] == '1', 'Invalid Build 246 delivery request')
        build = recover246.downstream(int(recovery), os.environ['GITHUB_SHA'])
    elif not source:
        build = publisher(int(run_id), tag, sha)
    require(build, 'Original publication did not opt into MosAPI')
    subprocess.run(['git', 'merge-base', '--is-ancestor', sha, 'HEAD'], check=True)
    require(api('commits/refs/tags/' + tag)['sha'] == sha, 'Tag changed')
    folder.mkdir()
    subprocess.run(['gh', 'release', 'download', tag, '--repo', wc.REPO, '--dir', str(folder),
                    *(arg for name in FILES for arg in ('--pattern', name))], check=True)
    verify_files(folder, release, tag, sha, build)
    message = wc.release_message(dict(CHANNEL='full', GITHUB_REF_NAME=tag, GITHUB_SHA=sha,
                                      GITHUB_RUN_ID=run_id, GITHUB_RUN_NUMBER=str(build)))
    (folder / 'message').write_text(message.replace('正式发布', '正式附件已同步至 MosAPI', 1))
    (folder / 'sha').write_text(sha)
    output('ready')


def output(name):
    with open(os.environ['GITHUB_OUTPUT'], 'a') as stream:
        print(name + '=true', file=stream)


class Journal:
    """One GitHub deployment per tag. Serialize writers via workflow concurrency."""

    def __init__(self, folder, tag, *, fixed=False):
        require_new_tag(tag, legacy=not fixed)
        sha = (folder / 'sha').read_text()
        environment = 'axiom-release-mosapi' if fixed else 'sdk-mosapi-' + tag
        fingerprint = digest((folder / 'release.json').read_bytes() + (folder / 'SHA256SUMS').read_bytes())
        self.fixed = fixed
        self.prefix = 'axiom-mosapi:' + tag + ':' if fixed else ''
        fingerprint = self.prefix + fingerprint
        self.index = 'deployments?environment=' + environment + '&per_page=100'
        entries = self.select(pages(self.index))
        if not entries:
            entries = [api('deployments', dict(ref=sha, environment=environment, description=fingerprint,
                                               auto_merge=False, required_contexts=[], production_environment=False))]
        entry, = entries
        require(entry['sha'] == sha and entry['description'] == fingerprint, 'Changed publication or deployment')
        if fixed: self.require_automation(entry)
        self.identity = entry['id'], sha, fingerprint
        self.path = f"deployments/{entry['id']}/statuses"
        self.records = {}
        self.history = self.snapshot()
        for status in self.history:
            key, value = status['description'].split('=')
            state = status['state']
            previous = self.records.get(key, (None,))[0]
            require(previous != 'success' and
                    ((state == 'pending' and previous in (None, 'failure') and value == '0')
                     or (state == 'failure' and key == 'wecom' and previous == 'pending' and value == '0')
                     or (state == 'success' and previous == 'pending' and re.fullmatch('[1-9][0-9]*', value))),
                    'Conflicting deployment receipts')
            self.records[key] = state, int(value)

    def select(self, entries):
        if not self.prefix:
            return entries
        selected = [item for item in entries if isinstance(item.get('description'), str)
                    and item['description'].startswith(self.prefix)]
        require(len(selected) <= 1, 'Ambiguous fixed delivery journal')
        return selected

    @staticmethod
    def require_automation(item):
        creator = item.get('creator')
        require(isinstance(creator, dict) and creator.get('id') == 41898282
                and creator.get('login') == 'github-actions[bot]', 'Untrusted delivery journal writer')

    def snapshot(self):
        entry, = self.select(pages(self.index))
        require((entry['id'], entry['sha'], entry['description']) == self.identity, 'Deployment replaced')
        records = pages(self.path + '?per_page=100')
        if self.fixed:
            self.require_automation(entry)
            ids = [status.get('id') for status in records]
            require(all(type(value) is int and value > 0 for value in ids) and len(ids) == len(set(ids)),
                    'Ambiguous delivery journal')
            for status in records: self.require_automation(status)
        return sorted(records, key=lambda s: s['id'])

    def record(self, key, state, value=0):
        require(self.snapshot() == self.history, 'Stale delivery journal')
        label = f'{key}={value}'
        result = api(self.path, dict(state=state, description=label, auto_inactive=False))
        require(result['state'] == state and result['description'] == label, 'Receipt not confirmed')
        if self.fixed: self.require_automation(result)
        self.history = self.history + [result]
        require(self.snapshot() == self.history, 'Concurrent or unconfirmed delivery')
        self.records[key] = state, value

    def once(self, key, write):
        state, value = self.records.get(key, ('failure', 0))
        if state == 'success':
            return positive(value)
        require(state == 'failure', f'Uncertain {key}. Reconcile {self.path} before retrying')
        self.record(key, 'pending')
        print('Starting', key, flush=True)
        value = positive(write())
        self.record(key, 'success', value)
        return value


def positive(value):
    require(type(value) is int and value > 0, 'Missing positive receipt ID')
    return value


def bearer(raw):
    match = re.fullmatch(r'(?i:Bearer[ \t]+)?([a-zA-Z0-9._~+/-]+=*)', raw.strip())
    require(match and match[1].lower() != 'bearer', 'Missing or malformed MOSAPI_TOKEN')
    return 'Bearer ' + match[1]


def request(path, body=None, mime='application/json'):
    headers = {'Authorization': bearer(os.getenv('MOSAPI_TOKEN', '')), 'Content-Type': mime}
    connection = http.client.HTTPSConnection('mosapi-admin.auditoryworks.co', timeout=120)
    try:
        connection.request('GET' if body is None else 'POST', '/v1/' + path, body, headers)
        with connection.getresponse() as response:
            require(200 <= response.status < 300, 'MosAPI returned HTTP ' + str(response.status))
            return json.load(response)
    finally:
        connection.close()


def upload(name, data):
    boundary = secrets.token_hex(24)
    info = json.dumps(dict(name=name, folder='562'))
    body = (f'--{boundary}\r\nContent-Disposition: form-data; name="files"; filename="{name}"\r\n'
            'Content-Type: application/octet-stream\r\n\r\n').encode() + data + (
            f'\r\n--{boundary}\r\nContent-Disposition: form-data; name="fileInfo"\r\n\r\n'
            f'{info}\r\n--{boundary}--\r\n').encode()
    item, = request('upload', body, 'multipart/form-data; boundary=' + boundary)
    return item['id']


def existing_update(tag):
    result = request('updates?publicationState=preview&filters[products][id][$eq]=659'
                     f'&filters[version][$eq]={tag}&pagination[pageSize]=2')
    require(result['meta']['pagination']['total'] == len(result['data']) <= 1, 'Ambiguous CMS updates')
    return positive(result['data'][0]['id']) if result['data'] else None


def recheck_automatic(folder, tag):
    from tools.release import github_read, recovery_state
    sha = (folder/'sha').read_text()
    if not re.fullmatch('[0-9a-f]{40}', sha): raise DeliveryError('Invalid verified source')
    reader = github_read.GitHubRead(os.environ['GH_TOKEN'])
    identity = {'ref':'refs/tags/'+tag, 'sha':sha}
    recovery_state.tag_ref(identity, reader.api)
    release = reader.api('releases/tags/'+tag)
    release['assets'] = recovery_state.items(reader.api, 'releases/'+str(release['id'])+'/assets')
    manifest = json.loads((folder/'release.json').read_text())
    verify_files(folder, release, tag, sha, manifest['buildNumber'], verified_tag=True)
    receipt = json.loads((folder/'automatic').read_text())
    if receipt is True:
        return None
    body = receipt['changelist']
    require(digest(release['body'].encode()) == receipt['body_sha256']
            and release['body'].startswith(body + '\n\n'), 'Changed release notes')
    return body


def descriptions(tag, body):
    content = wc.REPO_URL + '/releases/tag/' + tag
    if body is not None:
        from tools.ci import changelist
        content = changelist.checked(body, 'full') + '\n\n' + content
    require(len(content.encode('utf-8')) <= 4096, 'MosAPI description exceeds delivery budget')
    return [dict(locale=lang, content=content) for lang in ('en-us', 'zh-cn')]


def update(folder, tag, journal, *, fixed=False):
    require_new_tag(tag, legacy=not fixed)
    body = recheck_automatic(folder, tag) if fixed else None
    localized = descriptions(tag, body)
    bearer(os.getenv('MOSAPI_TOKEN', ''))
    product = os.getenv('MOSAPI_PRODUCT_ID')
    require(product == '659', 'Expected MOSAPI_PRODUCT_ID=659')
    prior = existing_update(tag)
    if prior:
        require(journal.records.get('update') == ('success', prior)
                and all(journal.records.get(name, ('',))[0] == 'success' for name in FILES),
                'Existing CMS update requires receipt reconciliation')
    else:
        require(journal.records.get('update', ('failure',))[0] == 'failure', 'Missing or uncertain CMS update')
    files = []
    for name in FILES:
        data = (folder / name).read_bytes()
        file_id = journal.once(name, lambda: upload(name, data))
        files.append(dict(type=name, file=dict(id=file_id), md5=hashlib.md5(data, usedforsecurity=False).hexdigest()))
    require(len({f['file']['id'] for f in files}) == len(FILES), 'Duplicate media IDs')
    slug = 'axiom-sdk-' + tag
    payload = dict(slug=slug, version=tag, state='alpha', type='optional', otaFiles=files,
                   date=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                   products=dict(disconnect=[], connect=[dict(id=int(product), position=dict(end=True))]),
                   descriptions=localized, imgFiles=[], extFiles=[])
    require(existing_update(tag) == prior, 'CMS changed during delivery')
    record = journal.once('update', lambda: request('updates', json.dumps(dict(data=payload)).encode())['data']['id'])
    fields = '&populate[descriptions]=*' if body is not None else ''
    result = request(f'updates/{record}?populate[otaFiles][populate]=*&populate[products]=*' + fields)['data']
    attrs = result['attributes']
    if body is not None:
        require(sorted((d['locale'], d['content']) for d in attrs.get('descriptions', []))
                == sorted((d['locale'], d['content']) for d in localized), 'MosAPI description readback mismatch')
    require(result['id'] == record and attrs['slug'] == slug and attrs['version'] == tag and attrs['state'] == 'alpha' and attrs['type'] == 'optional'
            and [p['id'] for p in attrs['products']['data']] == [int(product)]
            and sorted((f['type'], f['file']['data']['id'], f['md5']) for f in attrs['otaFiles'])
            == sorted((f['type'], f['file']['id'], f['md5']) for f in files), 'Update readback mismatch')
    require(existing_update(tag) == record, 'CMS update is not unique')
    if fixed: recheck_automatic(folder, tag)
    if not fixed and journal.records.get('wecom', (None,))[0] != 'success':
        # Pass only the verified readback to the notification step. A stale
        # workspace or a changed deployment cannot authorize another send.
        (folder / 'verified-update').write_text(notification_binding(folder, journal))
        output('notify')


def notification_binding(folder, journal):
    return digest(json.dumps([journal.path, journal.records['update'], journal.records.get('wecom'),
                              digest((folder / 'message').read_bytes()),
                              [journal.records[name] for name in FILES]], separators=(',', ':')).encode())


def notify(folder, journal):
    message = (folder / 'message').read_text()
    key = os.getenv('WECOM_ROBOTS_KEY', '').strip()
    require(re.fullmatch('[a-zA-Z0-9_-]+', key), 'Missing or invalid WECOM_ROBOTS_KEY')
    require(journal.records.get('update', (None,))[0] == 'success', 'Missing update receipt')

    def send():
        try:
            wc.send_message(key, message)
        except ValueError as error:
            if str(error).startswith('WeCom rejected the release notification with errcode '):
                journal.record('wecom', 'failure')
                raise DeliveryError(str(error)) from None
            raise
        return 1

    journal.once('wecom', send)


def main(command):
    folder = Path(os.environ['RUNNER_TEMP']) / 'mosapi'
    fixed = os.environ.get('AXIOM_MOSAPI_FIXED') == 'true'
    tag = (folder/'tag').read_text() if fixed else os.environ['TAG']
    require_new_tag(tag, legacy=not fixed)
    if command == 'verify':
        verify(folder, tag)
    elif command == 'update':
        update(folder, tag, Journal(folder, tag, fixed=fixed), fixed=fixed)
    elif command == 'notify':
        require(not fixed, 'Automatic delivery is notified by the release workflow')
        journal = Journal(folder, tag)
        require((folder / 'verified-update').read_text() == notification_binding(folder, journal),
                'Stale update confirmation')
        notify(folder, journal)


if __name__ == '__main__':
    try:
        main(sys.argv[1])
    except DeliveryError as error:
        sys.exit(str(error))
    except Exception:
        sys.exit('Delivery stopped. Check the publication and deployment receipts before retrying.')
