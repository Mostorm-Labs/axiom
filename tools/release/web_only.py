"""Single-version, protected-branch Web release. Never creates a tag or GitHub release."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from tools.release import registry_preflight as registry, version_pr, web_first as web
from tools.release.continuation import check_workflows
from tools.release.registry_receipt import api, REPO
from tools.release.version_identity import read_identity, SEMVER

VERSION = '2.12.0'
BRANCH = 'web-release/' + VERSION
REF = 'refs/heads/' + BRANCH
ENVIRONMENT = 'axiom-web-release-2120'
DIRECTORY = Path('out/web-only').resolve()
ARCHIVE = Path('out/assets') / web.ARCHIVE


def require(ok):
    if not ok:
        raise ValueError('Unverified Web-only release')


def context():
    e = os.environ
    sha, run, build = e['GITHUB_SHA'], e['GITHUB_RUN_ID'], e['GITHUB_RUN_NUMBER']
    require(e['GITHUB_REF'] == REF and e['GITHUB_REF_PROTECTED'] == 'true'
            and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch' and e['GITHUB_RUN_ATTEMPT'] == '1'
            and e['GITHUB_REPOSITORY_ID'] == '1306396623' and e['GITHUB_REPOSITORY'] == REPO
            and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR'] == 'luckievan'
            and e['GITHUB_WORKFLOW_REF'] == REPO + '/.github/workflows/sdk-preview-release.yml@' + REF
            and e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e['RUNNER_ARCH'] == 'X64' and re.fullmatch('[0-9a-f]{40}', sha)
            and all(re.fullmatch('[1-9][0-9]*', n) for n in (run, build))
            and read_identity(web.ROOT, {})['version'] == VERSION)
    tree = subprocess.check_output(['git', 'rev-parse', 'HEAD^{tree}'], text=True).strip()
    require(subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip() == sha)
    subprocess.run(['git', 'diff', '--exit-code', '--quiet', 'HEAD'], check=True)
    if e['GITHUB_JOB'] == 'web':
        require(e['AXIOM_BUILD_NUMBER'] == build and e['WEB_AUTHORIZATION'] == '/'.join((sha, tree, run)))
    else:
        require(e['GITHUB_JOB'] == 'admit')
    return dict(sha=sha, tree=tree, run=run, build=build, version=VERSION)


def controls():
    path = 'environments/' + ENVIRONMENT
    env = api(path)
    require(env['name'] == ENVIRONMENT and env['can_admins_bypass'] is False
            and env['deployment_branch_policy'] == dict(protected_branches=False, custom_branch_policies=True))
    review, = [r for r in env['protection_rules'] if r['type'] == 'required_reviewers']
    require(review['reviewers'])
    policies = api(path + '/deployment-branch-policies')
    rule, = policies['branch_policies']
    require(policies['total_count'] == 1 and rule['type'] == 'branch' and rule['name'] == BRANCH)
    rules = api('rules/branches/web-release%2F' + VERSION + '?per_page=100')
    require(len(rules) < 100 and {'creation', 'update', 'deletion'} <= {r['type'] for r in rules})
    require(not api('git/matching-refs/tags/v' + VERSION))


def authorize(c):
    e = os.environ
    require(e['CONTROL_SHA'] == c['sha'] and
            e['CONTROL_REF'] == REPO + '/.github/workflows/web-only.yml@refs/heads/main')
    tested, checks = e['WEB_EVIDENCE'].split('/')
    require(re.fullmatch('[1-9][0-9]*', checks))
    controls()
    if e['GITHUB_JOB'] == 'web':
        approvals = api('actions/runs/' + c['run'] + '/approvals')
        require(any(a['state'] == 'approved' and a['user']['type'] == 'User'
                    and any(env['name'] == ENVIRONMENT for env in a['environments']) for a in approvals))
    version_pr.trusted(c['sha'], tested, int(checks))
    check_workflows('HEAD^1', 'HEAD', 'v' + VERSION)
    for ref in ('main', 'web-release%2F' + VERSION):
        require(api('branches/' + ref)['commit']['sha'] == c['sha'])
    print('Verified Web release', json.dumps(c, sort_keys=True))


def prepare(c):
    source = DIRECTORY / 'source'
    identity = web.prepare_package(ARCHIVE, source, c['sha'])
    require(identity['version'] == VERSION and str(identity['buildNumber']) == c['build'])
    manifest = json.loads((source / 'package.json').read_text())
    require(not any(manifest.get(k) for k in ('dependencies', 'optionalDependencies', 'peerDependencies')))
    web.command(DIRECTORY, 'npm', 'pack', './source', '--offline', '--ignore-scripts')
    tarball = DIRECTORY / f'mostorm-axiom-{VERSION}.tgz'
    integrity = web.digest(tarball)
    web.consume(DIRECTORY / 'candidate', tarball, source, c)
    sdk = DIRECTORY / 'candidate/node_modules' / web.WEB
    subprocess.run(['node', 'verification/sdk_js/verify_shape_type_change.mjs', sdk, DIRECTORY / 'shape'],
                   check=True, timeout=300)
    require(web.digest(tarball) == integrity)
    receipt = dict(c, integrity=integrity, archive=web.sha256(ARCHIVE))
    (DIRECTORY / 'verified.json').write_text(json.dumps(receipt))
    print('Verified Web package', json.dumps(receipt, sort_keys=True))


def available():
    path = '/@mostorm%2faxiom'
    status, package = registry.get(path)
    tags = package['dist-tags']
    require(status == 200 and package['name'] == web.WEB and tags['latest'] in package['versions'])
    target = tuple(map(int, VERSION.split('.')))
    require(re.fullmatch(SEMVER, tags['latest']) and all(
        tuple(map(int, v.split('.'))) < target for v in package['versions'] if re.fullmatch(SEMVER, v)))
    require(registry.check({web.WEB: VERSION}, '', registry.get) == {web.WEB + '@' + VERSION: 'available'})
    return tags


def publish(c):
    receipt = json.loads((DIRECTORY / 'verified.json').read_text())
    tarball = DIRECTORY / f'mostorm-axiom-{VERSION}.tgz'
    integrity = web.digest(tarball)
    require(receipt == dict(c, integrity=integrity, archive=web.sha256(ARCHIVE)))
    cli = Path(shutil.which('npm')).resolve()
    require(cli == (web.ROOT / '.deps/node/lib/node_modules/npm/bin/npm-cli.js').resolve(strict=True))
    tags = available()
    try:
        web.command(DIRECTORY, 'node', web.ROOT / 'tools/release/web_put.cjs', cli, tarball,
                    integrity, VERSION, publish=True)
    except (subprocess.SubprocessError, TimeoutError):
        print('Unconfirmed PUT. Readback only.')
    downloaded = DIRECTORY / 'registry.tgz'
    web.download(c, integrity, downloaded, tarball.stat().st_size)
    status, package = registry.get('/@mostorm%2faxiom')
    require(status == 200 and package['dist-tags'] == dict(tags, latest=VERSION))
    web.consume(DIRECTORY / 'readback', downloaded, DIRECTORY / 'source', c)
    print('Installed verified Web latest', json.dumps(receipt, sort_keys=True))


if __name__ == '__main__':
    operation, = sys.argv[1:]
    candidate = context()
    if operation == 'admit':
        require(os.environ['GITHUB_JOB'] == 'admit')
        authorize(candidate)
    else:
        require(os.environ['GITHUB_JOB'] == 'web')
        {'approved': authorize, 'prepare': prepare, 'publish': publish}[operation](candidate)
