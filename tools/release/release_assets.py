"""Reconcile only this job's verified GitHub packet. Never clobber or delete."""
import json
import os
from pathlib import Path
import subprocess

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


def read():
    e = os.environ
    prefix = 'repos/Mostorm-Labs/axiom/'
    for ref in ('refs/heads/main', e['GITHUB_REF']):
        data = json.loads(subprocess.check_output(['gh', 'api', prefix + 'commits/' + ref]))
        require(data['sha'] == e['GITHUB_SHA'])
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
    subprocess.run(['gh', 'release', action, os.environ['GITHUB_REF_NAME'], *args], check=True, timeout=300)


def complete(root, expected):
    claims = root / '.claims'
    claims.mkdir(exist_ok=True)

    def once(key, *args):
        claim = claims / key
        require(not claim.exists())
        claim.touch(exist_ok=False)
        try:
            write(*args)
        except (TimeoutError, subprocess.SubprocessError):
            pass  # Only the readback can authorize the next operation.
        return read()

    item = read()
    if item is None:
        require(not any(claims.iterdir()))
        item = once('create', 'create', '--verify-tag', '--target', os.environ['GITHUB_SHA'], '--draft',
                    '--title', 'Axiom SDK ' + os.environ['DISPLAY_VERSION'], '--notes-file', 'release-notes.txt')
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
