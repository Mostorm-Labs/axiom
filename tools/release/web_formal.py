"""Formal current-main Web publication; never creates a tag or another package."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from tools.ci import version_scope
from tools.release import pagination, registry_preflight as registry, tag_admission, version_release, web_first as web
from tools.release.registry_receipt import api, REPO
from tools.release.version_identity import MAX_BUILD, SEMVER, read_identity

DIRECTORY = Path('out/web-formal').resolve()
ARCHIVE = Path('out/assets') / web.ARCHIVE
WORKFLOW = '.github/workflows/sdk-preview-release.yml'
ENVIRONMENT = 'axiom-release-publish'


def require(value):
    if not value:
        raise ValueError('Unverified formal Web release')


def context(e, payload):
    inputs = payload['inputs']
    sha = e['GITHUB_SHA']
    false = (False, 'false', '', None)
    require(e['GITHUB_REPOSITORY'] == REPO and e['GITHUB_REPOSITORY_ID'] == '1306396623'
            and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch' and e['GITHUB_REF'] == 'refs/heads/main'
            and e['GITHUB_REF_PROTECTED'] == 'true' and e['GITHUB_RUN_ATTEMPT'] == '1'
            and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR'] == 'luckievan'
            and e['GITHUB_WORKFLOW_REF'] == REPO + '/' + WORKFLOW + '@refs/heads/main'
            and e['GITHUB_WORKFLOW_SHA'] == sha == e['CONTROL_SHA']
            and e['CONTROL_REF'] == REPO + '/.github/workflows/web-formal.yml@refs/heads/main'
            and e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e['RUNNER_ARCH'] == 'X64' and re.fullmatch('[0-9a-f]{40}', sha)
            and inputs['web_formal'] in (True, 'true') and inputs['reviewed_sha'] == sha
            and inputs.get('web_preview', 'off') == 'off'
            and all(inputs.get(k) in false for k in ('web_only', 'publish_release', 'browser_probe_only',
                        'protocol_validate', 'protocol_publish', 'protocol_source_run', 'protocol_source_revision')))
    run, build, actor = (e['GITHUB_RUN_ID'], e['GITHUB_RUN_NUMBER'], e['GITHUB_ACTOR_ID'])
    require(all(re.fullmatch('[1-9][0-9]*', v) for v in (run, build, actor)) and int(build) <= MAX_BUILD)
    identity = read_identity(web.ROOT, {})
    require(identity['buildNumber'] == 0)
    tree = subprocess.check_output(['git', 'rev-parse', 'HEAD^{tree}'], text=True).strip()
    require(re.fullmatch('[0-9a-f]{40}', tree) and
            subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip() == sha)
    subprocess.run(['git', 'diff', '--exit-code', '--quiet', 'HEAD'], check=True)
    if e['GITHUB_JOB'] == 'web':
        require(e['AXIOM_BUILD_NUMBER'] == build)
    else:
        require(e['GITHUB_JOB'] in ('admit', 'notify'))
    return dict(sha=sha, tree=tree, run=run, build=build, version=identity['version'], actor=int(actor))


def authorize(c, e, *, read=api):
    """Re-read live main, version PR, policies, tag and release before publication."""
    sha, version = c['sha'], c['version']
    require(read('branches/main')['commit']['sha'] == sha)
    run = read('actions/runs/' + c['run'])
    require(run['id'] == int(c['run']) and run['run_number'] == int(c['build'])
            and run['path'] == WORKFLOW and run['event'] == 'workflow_dispatch'
            and run['head_sha'] == sha and run['head_branch'] == 'main' and run['run_attempt'] == 1
            and run['repository']['id'] == run['head_repository']['id'] == tag_admission.REPOSITORY_ID
            and run['actor']['login'] == run['triggering_actor']['login'] == e['GITHUB_ACTOR']
            and run['actor']['id'] == run['triggering_actor']['id'] == c['actor'])
    version_release.maintainer(read, dict(login=e['GITHUB_ACTOR'], id=c['actor'], type='User'))
    pulls = pagination.collect(read, 'commits/' + sha + '/pulls?per_page=100')
    require(len(pulls) == 1)
    pr = read('pulls/' + str(pulls[0]['number']))
    history = pagination.collect(read, 'actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha='
                                 + pr['head']['sha'] + '&per_page=100', 'workflow_runs')
    checked = version_release.latest_verification({'workflow_runs': history, 'total_count': len(history)},
                                                  pr['number'], pr['base']['sha'])
    parts = checked['display_title'].split()
    require(len(parts) == 7 and re.fullmatch('[0-9a-f]{40}', parts[4]) is not None)
    base, verified = version_release.evidence(sha, parts[4], checked['id'], version, api=read)
    require(verified['merge_commit_sha'] == sha and tag_admission.version_scope_verified(base, verified['head']['sha']))
    previous = json.loads(subprocess.check_output(['git', 'show', base + ':sdk/version.json']))['version']
    require(re.fullmatch(SEMVER, previous) and tuple(map(int, previous.split('.'))) < tuple(map(int, version.split('.'))))
    version_scope.validate_checkout()
    require(registry.coordinates()[registry.WEB] == version)
    info = read('environments/' + ENVIRONMENT)
    policies = read('environments/' + ENVIRONMENT + '/deployment-branch-policies?per_page=100')
    tag_admission.protected_environment(info, policies)
    refs = pagination.collect(read, 'git/matching-refs/tags/v' + version + '?per_page=100')
    require(not any(ref['ref'] == 'refs/tags/v' + version for ref in refs))
    releases = pagination.collect(read, 'releases?per_page=100')
    require(not any(release['tag_name'] == 'v' + version for release in releases))
    require(read('branches/main')['commit']['sha'] == sha)
    print('Verified current-main Web source', version, sha)


def prepare(c):
    source = DIRECTORY / 'source'
    identity = web.prepare_package(ARCHIVE, source, c['sha'])
    require(identity['version'] == c['version'] and str(identity['buildNumber']) == c['build'])
    manifest = json.loads((source / 'package.json').read_text())
    require(not any(manifest.get(k) for k in ('dependencies', 'optionalDependencies', 'peerDependencies')))
    web.command(DIRECTORY, 'npm', 'pack', './source', '--offline', '--ignore-scripts')
    tarball = DIRECTORY / f"mostorm-axiom-{c['version']}.tgz"
    integrity = web.digest(tarball)
    web.consume(DIRECTORY / 'candidate', tarball, source, c)
    subprocess.run(['node', 'verification/sdk_js/verify_shape_type_change.mjs',
                    DIRECTORY / 'candidate/node_modules' / web.WEB, DIRECTORY / 'shape'], check=True, timeout=300)
    require(web.digest(tarball) == integrity)
    receipt = dict(c, integrity=integrity, archive=web.sha256(ARCHIVE))
    (DIRECTORY / 'verified.json').write_text(json.dumps(receipt))
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        print('receipt=' + web.sha256(DIRECTORY / 'verified.json'), file=output)
    print('Verified Web package', json.dumps(receipt, sort_keys=True))


def available(version):
    status, package = registry.get('/@mostorm%2faxiom')
    require(status == 200 and package['name'] == web.WEB and isinstance(package['versions'], dict)
            and isinstance(package['dist-tags'], dict) and package['dist-tags'].get('latest') in package['versions'])
    target = tuple(map(int, version.split('.')))
    require(re.fullmatch(SEMVER, package['dist-tags']['latest']) and all(
        tuple(map(int, v.split('.'))) < target for v in package['versions'] if re.fullmatch(SEMVER, v)))
    require(registry.check_auto({web.WEB: version}, '', registry.get) == {web.WEB + '@' + version: 'available'})
    return package['dist-tags'].copy()


def publish(c):
    require(web.sha256(DIRECTORY / 'verified.json') == os.environ['VERIFIED_WEB_RECEIPT'])
    tarball = DIRECTORY / f"mostorm-axiom-{c['version']}.tgz"
    integrity = web.digest(tarball)
    receipt = json.loads((DIRECTORY / 'verified.json').read_text())
    require(receipt == dict(c, integrity=integrity, archive=web.sha256(ARCHIVE)))
    cli = Path(shutil.which('npm')).resolve()
    require(cli == (web.ROOT / '.deps/node/lib/node_modules/npm/bin/npm-cli.js').resolve(strict=True))
    tags = available(c['version'])
    try:
        web.command(DIRECTORY, 'node', web.ROOT / 'tools/release/web_put.cjs', cli, tarball,
                    integrity, c['version'], publish=True)
    except (subprocess.SubprocessError, TimeoutError):
        print('Unconfirmed PUT. Readback only.')
    downloaded = DIRECTORY / 'registry.tgz'
    web.download(c, integrity, downloaded, tarball.stat().st_size)
    status, package = registry.get('/@mostorm%2faxiom')
    require(status == 200 and package['dist-tags'] == dict(tags, latest=c['version']))
    web.consume(DIRECTORY / 'readback', downloaded, DIRECTORY / 'source', c)
    print('Installed verified Web latest', json.dumps(receipt, sort_keys=True))


if __name__ == '__main__':
    operation, = sys.argv[1:]
    candidate = context(os.environ, json.loads(Path(os.environ['GITHUB_EVENT_PATH']).read_text()))
    if operation == 'admit':
        authorize(candidate, os.environ)
    elif operation == 'prepare':
        prepare(candidate)
    elif operation == 'publish':
        authorize(candidate, os.environ)
        publish(candidate)
    else:
        raise ValueError('Unexpected Web operation')
