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


def publisher(run_id, tag, sha):
    path = f'actions/runs/{run_id}'
    run = api(path)
    require(run['path'] == '.github/workflows/sdk-preview-release.yml'
            and run['id'] == run_id and run['head_repository']['full_name'] == wc.REPO
            and run['repository']['full_name'] == wc.REPO and run['status'] == 'completed'
            and run['head_branch'] == tag and run['head_sha'] == sha
            and run['event'] in ('push', 'workflow_dispatch')
            and any(w['path'] == wc.REPO + '/.github/workflows/sdk-execute.yml@main'
                    for w in run.get('referenced_workflows', [])), 'Unexpected publisher')
    jobs = wc.gh_json('api', '--paginate', '--slurp', ROOT + path + '/attempts/1/jobs?per_page=100')
    published = [job for page in jobs for job in page['jobs']
                 if job['name'] == 'sdk / publish' and job['conclusion'] == 'success']
    if not published:
        return None
    job, = published
    if tag == HISTORIC:
        require(run_id == 51917728750 and sha == REVISION_241 and run['run_number'] == 241
                and run['event'] == 'push' and run['run_attempt'] == 1 and run['conclusion'] == 'failure',
                'Expected the original Build 241 run')
        confirm_history(51931459527, 'sdk-preview-release', tag, sha, 'sdk / recover-241',
                        'Verify Web and deliver only missing members with exact readback')
        confirm_history(51938727919, 'sdk-notify-241', 'main', '2c39878186574621c1b9d541336f771f0ad2e81f',
                        'notify', 'Send WeCom notification')
    elif not any(s['name'] == ROUTE and s['conclusion'] == 'success' for s in job['steps']):
        return None
    require(any(s['name'] == 'Publish immutable release' and s['conclusion'] == 'success'
                for s in job['steps']), 'Missing formal publication')
    return run['run_number']


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify_files(folder, release, tag, sha, build):
    if tag == HISTORIC:
        require(digest((folder / 'release.json').read_bytes()) ==
                '47c8b9344995bca4927f658c6c4b763d4fdf8ea496bc98eadab3f5ced0c449d4'
                and digest((folder / 'SHA256SUMS').read_bytes()) ==
                '61223c889645558483b3f10a330676700cd4cddaea3ce8465bb5bd6dbdc21b5a',
                'Build 241 manifests changed')
    manifest = json.loads((folder / 'release.json').read_bytes())
    identity = wc.validate_manifest(manifest)
    require(manifest['format'] == 'axiom-consumer-release-v1' and manifest['source_revision'] == sha
            and identity['buildNumber'] == build and 'v' + identity['version'] == tag
            and wc.stable_version(release) == identity['displayVersion']
            and release['tag_name'] == tag and release['target_commitish'] == sha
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


def verify(folder, tag):
    require(re.fullmatch('v' + wc.SEMVER, tag), 'Expected a formal SDK tag')
    if tag == HISTORIC or os.getenv('UPLOAD_241') == 'true':
        require(tag == HISTORIC and os.getenv('UPLOAD_241') == 'true' and not os.getenv('SOURCE_RUN')
                and os.getenv('GITHUB_EVENT_NAME') == 'workflow_dispatch'
                and os.getenv('GITHUB_REF') == 'refs/heads/main', 'Build 241 requires explicit manual upload on main')
    else:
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
    if not source:
        build = publisher(int(run_id), tag, sha)
    require(build, 'Original publication did not opt into MosAPI')
    subprocess.run(['git', 'merge-base', '--is-ancestor', sha, 'HEAD'], check=True)
    require(api('commits/refs/tags/' + tag)['sha'] == sha, 'Tag changed')
    folder.mkdir()
    subprocess.run(['gh', 'release', 'download', tag, '--repo', wc.REPO, '--dir', str(folder),
                    *(arg for name in FILES for arg in ('--pattern', name))], check=True)
    verify_files(folder, release, tag, sha, build)
    if tag != HISTORIC:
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

    def __init__(self, folder, tag):
        sha = (folder / 'sha').read_text()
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


def update(folder, tag, journal):
    bearer(os.getenv('MOSAPI_TOKEN', ''))
    product = os.getenv('MOSAPI_PRODUCT_ID')
    require(product == '659', 'Expected MOSAPI_PRODUCT_ID=659')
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
                   descriptions=[dict(locale=lang, content=wc.REPO_URL + '/releases/tag/' + tag)
                                 for lang in ('en-us', 'zh-cn')], imgFiles=[], extFiles=[])
    record = journal.once('update', lambda: request('updates', json.dumps(dict(data=payload)).encode())['data']['id'])
    result = request(f'updates/{record}?populate[otaFiles][populate]=*&populate[products]=*')['data']
    attrs = result['attributes']
    require(result['id'] == record and attrs['slug'] == slug and attrs['version'] == tag
            and [p['id'] for p in attrs['products']['data']] == [int(product)]
            and sorted((f['type'], f['file']['data']['id'], f['md5']) for f in attrs['otaFiles'])
            == sorted((f['type'], f['file']['id'], f['md5']) for f in files), 'Update readback mismatch')
    if tag != HISTORIC and journal.records.get('wecom', (None,))[0] != 'success':
        output('notify')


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
    tag = os.environ['TAG']
    if command == 'verify':
        verify(folder, tag)
    elif command == 'update':
        update(folder, tag, Journal(folder, tag))
    elif command == 'notify':
        require(tag != HISTORIC, 'Build 241 was already announced')
        notify(folder, Journal(folder, tag))


if __name__ == '__main__':
    try:
        main(sys.argv[1])
    except DeliveryError as error:
        sys.exit(str(error))
    except Exception:
        sys.exit('Delivery stopped. Check the publication and deployment receipts before retrying.')
