"""One protected Web preview, with no Protocol publication or notification."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from tools.release import web_only as w
from tools.release.npm_preview_readback import npm_read, readback
from tools.release.npm_publish import prepare_web_preview, REGISTRY, WEB_PREVIEW_TAG
from tools.release.wecom_release import read_npm_identity

BASE = '2efba71ab4cae0a4c41046cf33219cf75d6c8f4e'
SDK = '2887b904b9b76c3cf21abe3b3fd5a7a5566ffeb4'
FILES = {'.github/workflows/single-preview.yml',
         '.github/workflows/sdk-preview-release.yml', 'tools/release/single_preview.py',
         'tools/release/tests/release-entry.test.cjs', 'tools/release/tests/test_single_preview.py', 'docs/planning/sdk/sdk-preview-release.md'}


def context():
    e = os.environ
    w.require(e['GITHUB_JOB'] == 'single-preview' and e['GITHUB_RUN_NUMBER'] == e['AXIOM_BUILD_NUMBER']
              and e['GITHUB_RUN_ATTEMPT'] == '1' and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch'
              and e['GITHUB_REF'] == w.REF and e['GITHUB_REF_PROTECTED'] == 'true'
              and e['GITHUB_REPOSITORY_ID'] == '1306396623' and e['GITHUB_REPOSITORY'] == w.REPO
              and e['GITHUB_WORKFLOW_REF'] == w.REPO + '/.github/workflows/sdk-preview-release.yml@' + w.REF
              and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR'] == 'luckievan'
              and e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux')
    sha = e['GITHUB_SHA']
    w.require(e['CONTROL_SHA'] == sha and
              e['CONTROL_REF'] == w.REPO + '/.github/workflows/single-preview.yml@refs/heads/main')
    w.require(subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip() == sha)
    subprocess.run(['git', 'diff', '--quiet', 'HEAD'], check=True)
    return sha, int(e['GITHUB_RUN_NUMBER']), e['GITHUB_RUN_ID']


def source(sha):
    w.controls()
    for ref in ('main', 'web-release%2F2.12.0'):
        branch = w.api('branches/' + ref)
        w.require(branch['commit']['sha'] == sha and (ref == 'main' or branch['protected']))
    page = w.api('actions/workflows/sdk-preview-release.yml/runs?branch=web-release%2F2.12.0&per_page=100')
    w.require(page['total_count'] == len(page['workflow_runs']) == 1)
    run, = page['workflow_runs']
    w.require(str(run['id']) == os.environ['GITHUB_RUN_ID'] and run['run_attempt'] == 1
              and str(run['run_number']) == os.environ['AXIOM_BUILD_NUMBER']
              and run['head_sha'] == sha and run['event'] == 'workflow_dispatch'
              and run['head_branch'] == w.BRANCH and run['repository']['id'] == 1306396623)
    pr = w.api('pulls/310')
    commit = w.api('git/commits/' + sha)
    w.require(pr['merged'] and pr['merge_commit_sha'] == sha and pr['base']['ref'] == 'main'
              and pr['base']['sha'] == BASE and pr['head']['repo']['id'] == 1306396623
              and w.version_pr.owner(pr['merged_by']) and w.version_pr.owner(pr['user'])
              and commit['sha'] == sha and commit['verification']['verified']
              and [p['sha'] for p in commit['parents']] == [BASE, pr['head']['sha']])
    def changed(base):
        return set(subprocess.check_output(['git', 'diff', '--name-only', base, sha], text=True).splitlines())
    w.require(changed(BASE) == FILES and changed(SDK) == FILES | {
        '.github/workflows/web-only.yml', 'docs/sdk-version-pr.md', 'tools/ci/classify.py',
        'tools/release/tests/test_web_2120.py',
        'tools/release/web_2120.py'})


def deliver(root, sha, build, run):
    receipt = root / 'build/evidence/npm-preview.json'
    w.require(w.web.sha256(receipt) == os.environ['PREVIEW_RECEIPT'])
    version = f'2.12.0-web.{run}.1'
    archive = root / 'web-preview' / f'mostorm-axiom-{version}.tgz'
    w.require(json.loads(receipt.read_text()) == dict(version=version, filename=archive.name,
              source_revision=sha, sha256=w.web.sha256(archive)))
    w.require(read_npm_identity(archive, version) == dict(version=version, revision=sha, buildNumber=build))
    source_dir = root / 'checked-source'
    w.require(prepare_web_preview(root / 'assets' / w.web.ARCHIVE, source_dir, sha, build, run, '1') == version)
    package = json.loads((source_dir / 'package.json').read_text())
    w.require(not any(package.get(k) for k in ('dependencies', 'optionalDependencies', 'peerDependencies')))
    identity = dict(version='2.12.0', build=str(build))
    w.web.consume(root / 'candidate', archive, source_dir, identity)
    integrity = w.web.digest(archive)
    before = readback(version)
    w.require(before['status'] == 'absent' and before['tags']['latest'])
    tags = json.loads(npm_read('view', w.web.WEB, 'dist-tags', '--json'))
    w.require(tags['latest'] == before['tags']['latest'] and version not in tags.values())
    try:
        subprocess.run(['npm', 'publish', str(archive), '--ignore-scripts', '--access=restricted',
                        '--tag=' + WEB_PREVIEW_TAG, '--registry=' + REGISTRY, '--fetch-retries=0',
                        '--fetch-timeout=210000', '--logs-max=0'], cwd=root, timeout=240, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except subprocess.SubprocessError:
        print('Unconfirmed preview write. Readback only.')
    after = readback(version)
    w.require(after['status'] == 'present' and after['dist']['integrity'] == integrity
              and json.loads(npm_read('view', w.web.WEB, 'dist-tags', '--json')) == dict(tags, **{WEB_PREVIEW_TAG: version}))
    exact = json.loads(npm_read('view', w.web.WEB + '@' + version, 'dist.tarball', '--json'))
    w.require(exact == f'{REGISTRY}{w.web.WEB}/-/axiom-{version}.tgz')
    result, = json.loads(npm_read('pack', w.web.WEB + '@' + version, '--ignore-scripts', '--json',
                                  '--pack-destination', str(root)))
    downloaded = root / archive.name
    w.require(result['filename'] == archive.name and w.web.digest(downloaded) == integrity)
    w.web.consume(root / 'installed', downloaded, source_dir, identity)
    print(version, sha, build, integrity, w.web.sha256(root / 'assets' / w.web.ARCHIVE))


if __name__ == '__main__':
    operation, = sys.argv[1:]
    sha, build, run = context()
    if operation == 'source':
        source(sha)
    else:
        w.require(operation == 'publish')
        with tempfile.TemporaryDirectory() as home:
            config = Path(home) / 'npmrc'
            config.write_text('@mostorm:registry=https://npm.nearhub.cc/\n//npm.nearhub.cc/:_authToken=${NODE_AUTH_TOKEN}\n')
            os.environ.update(HOME=home, NPM_CONFIG_USERCONFIG=str(config), NPM_CONFIG_CACHE=home + '/cache')
            deliver(Path('out').resolve(), sha, build, run)
