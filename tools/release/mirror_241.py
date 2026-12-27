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
HISTORIC = 'v2.10.8'
REVISION_241 = 'fff43c1099517aac6f93016fc90abe20cea18f6c'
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


def confirm_history(run_id, workflow, branch, sha, job, step):
    path = f'actions/runs/{run_id}'
    run = api(path)
    require(run['id'] == run_id and run['path'] == f'.github/workflows/{workflow}.yml'
            and run['repository']['full_name'] == run['head_repository']['full_name'] == wc.REPO
            and run['event'] == 'workflow_dispatch' and run['head_branch'] == branch
            and run['head_sha'] == sha and run['run_attempt'] == 1 and run['conclusion'] == 'success',
            'Unexpected Build 241 recovery or notification')
    jobs = api(path + '/attempts/1/jobs?per_page=100')['jobs']
    require(any(j['name'] == job and j['conclusion'] == 'success'
                and any(s['name'] == step and s['conclusion'] == 'success' for s in j['steps'])
                for j in jobs), 'Missing Build 241 recovery or notification evidence')


def verify(folder):
    require(os.getenv('MOSAPI_PRODUCT_ID') == '659', 'Expected Axiom product 659')
    require(api('commits/refs/tags/' + HISTORIC)['sha'] == REVISION_241, 'Tag moved')
    release = api('releases/tags/' + HISTORIC)
    require(release['id'] == 498199641 and release['tag_name'] == HISTORIC
            and wc.stable_version(release) == '2.10.8.241' and release['target_commitish'] == REVISION_241
            and release['author']['login'] == 'github-actions[bot]', 'Wrong release')
    run = api('actions/runs/51917728750')
    require(run['head_sha'] == REVISION_241 and run['head_branch'] == HISTORIC and run['event'] == 'push'
            and run['run_number'] == 241 and run['path'] == '.github/workflows/sdk-preview-release.yml'
            and run['head_repository']['full_name'] == wc.REPO, 'Wrong Build 241 publisher')
    jobs = api('actions/runs/51917728750/attempts/1/jobs?per_page=100')['jobs']
    require(any(j['name'] == 'sdk / publish' and j['conclusion'] == 'success' for j in jobs),
            'Missing successful GitHub publication')
    confirm_history(51931459527, 'sdk-preview-release', HISTORIC, REVISION_241, 'sdk / recover-241',
                    'Verify Web and deliver only missing members with exact readback')
    confirm_history(51938727919, 'sdk-notify-241', 'main', '2c39878186574621c1b9d541336f771f0ad2e81f',
                    'notify', 'Send WeCom notification')
    folder.mkdir()
    subprocess.run(['gh', 'release', 'download', HISTORIC, '--repo', wc.REPO, '--dir', str(folder),
                    *(arg for name in FILES for arg in ('--pattern', name))], check=True)
    check_files(folder)
    for name in FILES:
        asset, = [a for a in release['assets'] if a['name'] == name]
        data = (folder / name).read_bytes()
        require(asset['state'] == 'uploaded' and asset['size'] == len(data)
                and asset['digest'] == 'sha256:' + digest(data), 'Asset mismatch: ' + name)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def check_files(folder):
    require(digest((folder / 'release.json').read_bytes()) ==
            '47c8b9344995bca4927f658c6c4b763d4fdf8ea496bc98eadab3f5ced0c449d4'
            and digest((folder / 'SHA256SUMS').read_bytes()) ==
            '61223c889645558483b3f10a330676700cd4cddaea3ce8465bb5bd6dbdc21b5a',
            'Changed Build 241 manifests')
    manifest = json.loads((folder / 'release.json').read_bytes())
    require(manifest['source_revision'] == REVISION_241 and manifest['sdk_version'] == '2.10.8.241',
            'Wrong manifest')
    sums = {name: sha for sha, name in (line.split('  ') for line in (folder / 'SHA256SUMS').read_text().splitlines())}
    for name in FILES[:-2]:
        require(sums[name] == manifest['assets'][name] == digest((folder / name).read_bytes()), name)


class Journal:
    """One GitHub deployment per tag. Serialize writers via workflow concurrency."""

    def __init__(self, folder, tag):
        sha = REVISION_241
        environment = 'sdk-mosapi-' + tag
        fingerprint = digest((folder / 'release.json').read_bytes() + (folder / 'SHA256SUMS').read_bytes())
        entries = pages('deployments?environment=' + environment + '&per_page=100')
        if not entries:
            entries = [api('deployments', dict(ref=sha, environment=environment, description=fingerprint,
                                               auto_merge=False, required_contexts=[], production_environment=False))]
        entry, = entries
        require(entry['sha'] == sha and entry['description'] == fingerprint, 'Changed publication or deployment')
        self.path = f"deployments/{entry['id']}/statuses"
        self.records = {}
        for status in sorted(pages(self.path + '?per_page=100'), key=lambda s: s['id']):
            key, value = status['description'].split('=')
            self.records[key] = status['state'], int(value)

    def record(self, key, state, value=0):
        label = f'{key}={value}'
        result = api(self.path, dict(state=state, description=label, auto_inactive=False))
        require(result['state'] == state and result['description'] == label, 'Receipt not confirmed')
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


def existing():
    result = request('updates?publicationState=preview&filters[products][id][$eq]=659'
                     '&filters[version][$eq]=v2.10.8&pagination[pageSize]=2')
    require(result['meta']['pagination']['total'] == len(result['data']) <= 1, 'Ambiguous update list')
    return positive(result['data'][0]['id']) if result['data'] else None


def update(folder):
    tag = HISTORIC
    bearer(os.getenv('MOSAPI_TOKEN', ''))
    product = os.getenv('MOSAPI_PRODUCT_ID')
    require(product == '659', 'Expected MOSAPI_PRODUCT_ID=659')
    check_files(folder)
    prior = existing()
    journal = Journal(folder, tag)
    if prior:
        require(journal.records.get('update') == ('success', prior), 'Existing CMS update requires reconciliation')
    else:
        require('update' not in journal.records, 'Missing or uncertain previous update')
    files = []
    for name in FILES:
        data = (folder / name).read_bytes()
        if prior:
            require(journal.records.get(name, ('',))[0] == 'success', 'Missing media receipt')
        file_id = journal.once(name, lambda: upload(name, data))
        files.append(dict(type=name, file=dict(id=file_id), md5=hashlib.md5(data, usedforsecurity=False).hexdigest()))
    require(len({f['file']['id'] for f in files}) == len(FILES), 'Duplicate media IDs')
    slug = 'axiom-sdk-' + tag
    payload = dict(slug=slug, version=tag, state='alpha', type='optional', otaFiles=files,
                   date=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                   products=dict(disconnect=[], connect=[dict(id=int(product), position=dict(end=True))]),
                   descriptions=[dict(locale=lang, content=wc.REPO_URL + '/releases/tag/' + tag)
                                 for lang in ('en-us', 'zh-cn')], imgFiles=[], extFiles=[])
    require(existing() == prior, 'CMS changed during delivery')
    record = journal.once('update', lambda: request('updates', json.dumps(dict(data=payload)).encode())['data']['id'])
    result = request(f'updates/{record}?populate[otaFiles][populate]=*&populate[products]=*')['data']
    attrs = result['attributes']
    require(result['id'] == record and attrs['slug'] == slug and attrs['version'] == tag
            and [p['id'] for p in attrs['products']['data']] == [int(product)]
            and sorted((f['type'], f['file']['data']['id'], f['md5']) for f in attrs['otaFiles'])
            == sorted((f['type'], f['file']['id'], f['md5']) for f in files), 'Update readback mismatch')
    require(existing() == record, 'Unique update not confirmed')
    if not prior:
        require(attrs['state'] == 'alpha' and attrs['type'] == 'optional', 'Unexpected initial update state')
    for item in attrs['otaFiles']:
        media = item['file']['data']['attributes']
        size = (folder / item['type']).stat().st_size
        require(abs(float(media['size']) * 1000 - size) <= 6, 'CMS media size mismatch')
    print('Verified eight media sizes and product 659, update', record, 'No notification.')


if __name__ == '__main__':
    try:
        root = Path(os.environ['RUNNER_TEMP']) / 'build241'
        {'verify': verify, 'deliver': update}[sys.argv[1]](root)
    except DeliveryError as error:
        sys.exit(str(error))
    except Exception:
        sys.exit('Stopped. Check deployment receipts and CMS before retrying.')
