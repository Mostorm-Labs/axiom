"""Control-only verification of the owner-directed partial #306 run."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

if __name__ == '__main__':
    # Executed with -I from a separate sparse checkout. Use the frozen SDK tools.
    sys.path.insert(0, str(Path.cwd()))

from tools.release import web_only as w
from tools.release.web_only import api, require, version_pr

SDK = '2887b904b9b76c3cf21abe3b3fd5a7a5566ffeb4'
TOOLS = 'a2cc2aea23715353b3c2e5b72c1cdcff14165c25'
HEAD = '1953d12520c2ec2f195668ad4cc5e50bb5859af0'
TREE = '68d9be55871a5cbee89b45c63f55f382b20db8e8'
TESTED = '5584899df4680bcb96cb14d601ee2633ec8ef81d'
RUN = 52588252810
VERSION_PR = dict(pr=306, base=TOOLS, head=HEAD, tested=TESTED, checks=RUN, merge=SDK, tree=TREE)
INSTRUCTION = 'c76de1bdcbb37feda675243b03c01453bdd4cc520c076e0cd8378fbee7753690'
OUTCOMES = '47e8514015bb02114832139e96a25e563aef710e88046e720a48a9fbf6d3ad17'
REQUIRED = {
    162722977433: ('sdk / SDK web', (
        'Check public JavaScript types', 'Build, test and verify package consumer',
        'Run python -m tools.ci.web_receipt produce out/ci-assets/axiom-sdk-js.zip',
        'Linux installed Web checks', 'Upload verified Web SDK for downstream consumers')),
    162722977411: ('semantic / semantic-codec / hosted-linux', (
        'Verify descriptors, codec, CTest and differential evidence',)),
    162723193385: ('release', ('Validate version PR', 'Run python3 -m tools.ci.release_suite')),
    162726859743: ('core / platform/pr-contract (web)', ('Enforce platform result',)),
    162728446755: ('mcp', ('Check same-run Web SDK archive before extraction',
                         'Verify SDK artifact and test isolated MCP consumer')),
}


def jobs_digest(jobs):
    rows = sorted((j['id'], j['name'], j['conclusion']) for j in jobs)
    return hashlib.sha256(json.dumps(rows, separators=(',', ':')).encode()).hexdigest()


def verify_jobs(page):
    jobs = page['jobs']
    require(page['total_count'] == len(jobs) == 54 and jobs_digest(jobs) == OUTCOMES)
    for job in jobs:
        require(job['run_id'] == RUN and job['run_attempt'] == 1 and job['head_sha'] == HEAD
                and job['status'] == 'completed')
    for number, (name, steps) in REQUIRED.items():
        job, = [j for j in jobs if j['id'] == number]
        require(job['name'] == name and job['conclusion'] == 'success')
        for label in steps:
            step, = [s for s in job['steps'] if s['name'] == label]
            require(step['conclusion'] == 'success')


def verify_run():
    page = api('actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=' + HEAD + '&per_page=100')
    require(page['total_count'] == 1)
    run, = page['workflow_runs']
    require(run['id'] == RUN and run['check_suite_id'] == 142218191722 and run['run_attempt'] == 1
            and run['repository']['id'] == run['head_repository']['id'] == version_pr.RID
            and run['event'] == 'pull_request' and run['head_sha'] == HEAD
            and run['path'] == '.github/workflows/pr-gate.yml' and run['workflow_id'] == 464187055
            and run['display_title'] == f'verify #306 main {TOOLS} {TESTED} 30 hosted'
            and run['status'] == 'completed' and run['conclusion'] == 'cancelled')
    verify_jobs(api(f'actions/runs/{RUN}/attempts/1/jobs?per_page=100'))
    print('Verified #306 Web evidence. Run cancelled, Windows native and Headless cancelled, pr-gate failed.')


def verify_sdk():
    pr = api('pulls/306')
    version_pr.identity(pr, w.VERSION)
    require(pr['number'] == 306 and pr['merged'] and pr['merge_commit_sha'] == SDK
            and pr['base']['sha'] == TOOLS and pr['head']['sha'] == HEAD
            and version_pr.owner(pr['user']) and version_pr.owner(pr['merged_by']))
    for sha in (SDK, TESTED):
        commit = api('git/commits/' + sha)
        require(commit['sha'] == sha and commit['tree']['sha'] == TREE
                and [p['sha'] for p in commit['parents']] == [TOOLS, HEAD]
                and (sha == TESTED or commit['verification']['verified']))
    reviews = api('pulls/306/reviews?per_page=100')
    require(len(reviews) < 100)
    version_pr.independent(pr, HEAD, reviews)
    verify_run()
    previous = json.loads(subprocess.check_output(['git', 'show', 'HEAD^1:sdk/version.json']))
    version_pr.candidate(previous, json.loads(Path('sdk/version.json').read_text()), pr)
    w.check_workflows('HEAD^1', 'HEAD', 'v' + w.VERSION)


def verify_control(control):
    def git(*args):
        return subprocess.check_output(['git', '-C', 'out/web-control', *args], text=True).strip()
    require(git('rev-parse', 'HEAD') == control and git('rev-parse', 'HEAD^1') == SDK)
    paths = set(git('diff', '--name-only', 'HEAD^1', 'HEAD').splitlines())
    require(paths == {'.github/workflows/web-only.yml', 'tools/ci/classify.py', 'tools/release/web_2120.py',
                      'tools/release/tests/test_web_2120.py', 'tools/release/tests/release-entry.test.cjs',
                      'docs/sdk-version-pr.md'})
    require(not git('status', '--porcelain'))


def verify_record(c, control, record):
    extra = record.pop('continuation')
    proof = extra['review']
    require(extra['instruction'] == INSTRUCTION and re.fullmatch('[a-f0-9]{64}', proof)
            and proof not in record['evidence'].values() and proof != INSTRUCTION)
    relation = extra['controlPR']
    require(type(relation['pr']) is int and relation['pr'] > 308 and relation['base'] == SDK
            and re.fullmatch('[a-f0-9]{40}', relation['tested'])
            and type(relation['checks']) is int and relation['checks'] > 0)
    verified = w.reviewed_merge(relation['pr'], control, relation['tested'], relation['checks'])
    require(verified == relation)
    tools = w.reviewed_merge(307, TOOLS, '145ae79540e7e5e318efd8c3e9cbe8dcb1bc80d4', 52586674793)
    evidence = dict(instruction=w.INSTRUCTION,
                    toolsReview='1f722ef0700e6cd8a3669a8eef3371602d8d6b9ebad4fd209e10cdad7f1bcddf',
                    versionReview='6672937c29b008545110a8377d2b6bdc90828f7c645f97a5308fbe38461c73c2')
    require(record == dict(w.release_record(c, VERSION_PR, tools), evidence=evidence))


def main(mode):
    c = w.context()
    control = os.environ['CONTROL_SHA']
    require(c['sha'] == SDK and c['tree'] == TREE and os.environ['WEB_EVIDENCE'] == f'{TESTED}/{RUN}'
            and os.environ['CONTROL_REF'] == w.REPO + '/.github/workflows/web-only.yml@refs/heads/main'
            and (mode, os.environ['GITHUB_JOB']) in (('admit', 'admit'), ('approved', 'web')))
    verify_control(control)
    w.controls()
    verify_sdk()
    if mode == 'approved':
        verify_record(c, control, json.loads(os.environ['WEB_AUTHORIZATION']))
    require(api('branches/main')['commit']['sha'] == control
            and api('branches/web-release%2F' + w.VERSION)['commit']['sha'] == SDK)


if __name__ == '__main__':
    main(sys.argv[1])
