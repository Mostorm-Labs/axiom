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
INSTRUCTION = 'edf88bfb24c518559f624362a7cb149e877250d9a13c052588f66d9c508215c0'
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
        require(e['AXIOM_BUILD_NUMBER'] == build)
    else:
        require(e['GITHUB_JOB'] == 'admit')
    return dict(sha=sha, tree=tree, run=run, build=build, version=VERSION)


def controls():
    path = 'environments/' + ENVIRONMENT
    env = api(path)
    require(env['name'] == ENVIRONMENT and env['can_admins_bypass'] is False
            and env['deployment_branch_policy'] == dict(protected_branches=False, custom_branch_policies=True))
    require([r['type'] for r in env['protection_rules']] == ['branch_policy'])
    policies = api(path + '/deployment-branch-policies')
    rule, = policies['branch_policies']
    require(policies['total_count'] == 1 and rule['type'] == 'branch' and rule['name'] == BRANCH)
    rules = api('rules/branches/web-release%2F' + VERSION + '?per_page=100')
    require(len(rules) < 100 and {'creation', 'update', 'deletion'} <= {r['type'] for r in rules})
    require(not api('git/matching-refs/tags/v' + VERSION))


def reviewed_merge(number, sha, tested, checks):
    """Verify both PRs independently of the environment authorization."""
    pr = api(f'pulls/{number}')
    require(pr['number'] == number and pr['merged'] and pr['merge_commit_sha'] == sha
            and version_pr.owner(pr['merged_by']) and pr['base']['ref'] == 'main'
            and pr['base']['repo']['id'] == pr['head']['repo']['id'] == version_pr.RID)
    base, head = pr['base']['sha'], pr['head']['sha']
    if number == 307:
        require(pr['head']['ref'] == 'luckievan/web-2120-existing-npm')
    real = api('git/commits/' + sha)
    probe = api('git/commits/' + tested)
    require(real['sha'] == sha and real['verification']['verified'] and probe['sha'] == tested
            and [p['sha'] for p in real['parents']] == [base, head] == [p['sha'] for p in probe['parents']]
            and real['tree']['sha'] == probe['tree']['sha'])
    reviews = api(f'pulls/{number}/reviews?per_page=100')
    require(len(reviews) < 100)
    version_pr.independent(pr, head, reviews)  # Still reject outstanding changes requested.
    run, jobs = version_pr.validation(number, base, head, tested, checks, legacy=True)
    require(run['workflow_id'] == 464187055 and run['event'] == 'pull_request'
            and run['path'] == '.github/workflows/pr-gate.yml')
    if number == 306:
        for name in ('sdk / SDK web', 'semantic / semantic-codec / hosted-linux'):
            job, = [j for j in jobs if j['name'] == name]
            require(job['conclusion'] == 'success' and job['head_sha'] == head)
    return dict(pr=number, base=base, head=head, tested=tested, checks=checks,
                merge=sha, tree=real['tree']['sha'])


def release_record(c, version, tools):
    return dict(repository=version_pr.RID, package=web.WEB, tag='latest', ref=REF,
                attempt=1, candidate=c, versionPR=version, toolsPR=tools)


def check_authorization(c, version):
    # The trusted control host alone provisions this one-run environment record.
    # No workflow input, PR output or repository file supplies the decision.
    record = json.loads(os.environ['WEB_AUTHORIZATION'])
    evidence = record.pop('evidence')
    require(set(evidence) == {'instruction', 'toolsReview', 'versionReview'}
            and all(re.fullmatch('[0-9a-f]{64}', v) for v in evidence.values())
            and evidence['instruction'] == INSTRUCTION and len(set(evidence.values())) == 3)
    tools = record['toolsPR']
    require(re.fullmatch('[0-9a-f]{40}', tools['tested'])
            and type(tools['checks']) is int and tools['checks'] > 0)
    verified = reviewed_merge(307, version['base'], tools['tested'], tools['checks'])
    require(record == release_record(c, version, verified))
    print('Control evidence digests', json.dumps(evidence, sort_keys=True))


def authorize(c):
    e = os.environ
    require(e['CONTROL_SHA'] == c['sha'] and
            e['CONTROL_REF'] == REPO + '/.github/workflows/web-only.yml@refs/heads/main')
    tested, checks = e['WEB_EVIDENCE'].split('/')
    require(re.fullmatch('[1-9][0-9]*', checks))
    controls()
    base, pr, merge = version_pr.merged_candidate(c['sha'], tested, int(checks), VERSION)
    require(pr['number'] == 306 and merge['tree']['sha'] == c['tree'])
    previous = json.loads(subprocess.check_output(['git', 'show', 'HEAD^1:sdk/version.json']))
    version_pr.candidate(previous, json.loads(Path('sdk/version.json').read_text()), pr)
    version = reviewed_merge(306, c['sha'], tested, int(checks))
    require(version['base'] == base)
    if e['GITHUB_JOB'] == 'web':
        check_authorization(c, version)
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
    if os.environ.get('GITHUB_OUTPUT'):
        with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
            print('receipt=' + web.sha256(DIRECTORY / 'verified.json'), file=output)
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
    require(web.sha256(DIRECTORY / 'verified.json') == os.environ['VERIFIED_WEB_RECEIPT'])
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
