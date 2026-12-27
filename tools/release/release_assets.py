"""Reconcile only this job's verified GitHub packet. Never clobber or delete."""
import json
import os
from pathlib import Path
import subprocess
import time

from tools.release.local_delivery import ROLES, sha256, verify_draft


def require(value):
    if not value:
        raise ValueError('Uncertain GitHub publication, reconcile before continuing')


def describe(p):
    require(p.is_file() and not p.is_symlink())
    return dict(name=p.name, size=p.stat().st_size, state='uploaded', digest='sha256:' + sha256(p))


def inventory(root):
    return {p.name: describe(p)
            for p in root.iterdir() if p.suffix == '.zip' or p.name in ('release.json', 'SHA256SUMS')}


def read(release_id=None):
    e = os.environ
    prefix = 'repos/Mostorm-Labs/axiom/'
    for ref in ('refs/heads/main', e['GITHUB_REF']):
        data = json.loads(subprocess.check_output(['gh', 'api', prefix + 'commits/' + ref]))
        require(data['sha'] == e['GITHUB_SHA'])
    if release_id is not None:
        require(type(release_id) is int and release_id > 0)
        item = json.loads(subprocess.check_output(['gh', 'api', prefix + 'releases/' + str(release_id)]))
        require(item['id'] == release_id and item['tag_name'] == e['GITHUB_REF_NAME'])
    else:
        pages = json.loads(subprocess.check_output(['gh', 'api', '--paginate', '--slurp', prefix + 'releases?per_page=100']))
        require(isinstance(pages, list) and pages and all(isinstance(page, list) for page in pages))
        found = [item for page in pages for item in page if item['tag_name'] == e['GITHUB_REF_NAME']]
        if not found:
            return None
        item, = found
    require(item['author']['login'] == 'github-actions[bot]' and item['target_commitish'] == e['GITHUB_SHA']
            and item['prerelease'] is False and item['name'] == 'Axiom SDK ' + e['DISPLAY_VERSION']
            and item['body'].replace('\r\n', '\n').strip() == Path('release-notes.txt').read_text().strip()
            and type(item['draft']) is bool and isinstance(item['assets'], list) and item['id'] > 0)
    return item


def write(action, *args):
    if action == 'create':
        body = dict(tag_name=os.environ['GITHUB_REF_NAME'], target_commitish=os.environ['GITHUB_SHA'],
                    draft=True, prerelease=False, name='Axiom SDK ' + os.environ['DISPLAY_VERSION'],
                    body=Path('release-notes.txt').read_text())
        # The REST create endpoint can mint a missing tag. Verify the existing
        # annotated ref and its target explicitly before sending any POST.
        prefix = 'repos/Mostorm-Labs/axiom/'
        ref = json.loads(subprocess.check_output(['gh', 'api', prefix + 'git/ref/tags/' + body['tag_name']]))
        require(ref['ref'] == 'refs/tags/' + body['tag_name'] and ref['object']['type'] == 'tag')
        obj = json.loads(subprocess.check_output(['gh', 'api', prefix + 'git/tags/' + ref['object']['sha']]))
        require(obj['tag'] == body['tag_name'] and obj['object']['type'] == 'commit'
                and obj['object']['sha'] == body['target_commitish'])
        response = json.loads(subprocess.check_output(
            ['gh', 'api', '--method', 'POST', 'repos/Mostorm-Labs/axiom/releases', '--input', '-'],
            input=json.dumps(body).encode(), timeout=300))
        require(response['draft'] is True and response['tag_name'] == body['tag_name']
                and type(response['id']) is int and response['id'] > 0)
        return response['id']
    subprocess.run(['gh', 'release', action, os.environ['GITHUB_REF_NAME'], *args], check=True, timeout=300)


def complete(root, expected):
    claims = root / '.claims'
    claims.mkdir(exist_ok=True)

    def once(key, *args):
        claim = claims / key
        require(not claim.exists())
        claim.touch(exist_ok=False)
        release_id = None
        try:
            release_id = write(*args)
        except (TimeoutError, subprocess.SubprocessError, json.JSONDecodeError):
            pass  # Only the readback can authorize the next operation.
        if key != 'create':
            return read(original)
        # A lost response only allows GETs. Never reissue the create.
        for delay in (0, 1, 2, 4, 8):
            time.sleep(delay)
            try:
                item = read(release_id)
            except subprocess.CalledProcessError:
                continue
            if item is not None:
                return item
        return None

    item = read()
    if item is None:
        require(not any(claims.iterdir()))
        item = once('create', 'create')
    require(item is not None)
    original = item['id']
    seen = set()
    while True:
        require(item is not None and item['id'] == original)
        names = set()
        for asset in item['assets']:
            name = asset['name']
            require(name in expected and name not in names and
                    all(asset[k] == v for k, v in expected[name].items()))
            names.add(name)
        require(seen <= names)
        require(not any((claims / key).exists() for key in expected.keys() - names))
        missing = sorted(expected.keys() - names)
        if not item['draft']:
            require(not missing)
            return
        if missing:
            name = missing[0]
            require(describe(root / name) == expected[name])
            seen = names | {name}
            item = once(name, 'upload', str(root / name))
        else:
            seen = names
            verify_draft(item, root, os.environ['GITHUB_REF_NAME'])
            item = once('edit', 'edit', '--draft=false', '--prerelease=false', '--latest=true')


if __name__ == '__main__':
    e = os.environ
    root = Path('release-assets')
    expected = inventory(root)
    public = {n for role in ROLES.values() for n in role if n.endswith('.zip')} | {'release.json', 'SHA256SUMS'}
    manifest = json.loads((root / 'release.json').read_text())
    require(e['GITHUB_REPOSITORY'] == 'Mostorm-Labs/axiom' and e['GITHUB_JOB'] == 'publish'
            and e['GITHUB_RUN_ATTEMPT'] == '1' and e['GITHUB_REF_PROTECTED'] == 'true'
            and e['GITHUB_REF'] == 'refs/tags/v' + manifest['version']
            and str(manifest['buildNumber']) == e['GITHUB_RUN_NUMBER']
            and manifest['source_revision'] == e['GITHUB_SHA'] and len(public) == 11
            and set(expected) == public and manifest['sdk_version'] == e['DISPLAY_VERSION']
            and '/actions/runs/' + e['GITHUB_RUN_ID'] + ')' in Path('release-notes.txt').read_text())
    complete(root, expected)
