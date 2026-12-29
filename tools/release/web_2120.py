"""Control-only verification of the owner-directed partial #306 and #309 runs."""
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


CONTROL = '2efba71ab4cae0a4c41046cf33219cf75d6c8f4e'
PR309 = dict(pr=309, base=SDK, head='5430fdb1960b5ec1948f78c0e314ef0594b06c01',
             tested='11ef482a7d9b0d017646db282d231709d0674877', merge=CONTROL,
             tree='7d5b15f8a945acc919478d56b45b381492640930', checks=52635740143)
OWNER309 = '683b72e66b28e653223e14a7938079f16ae9f82a3e29914e6efb9a7cf7d495f6'
REVIEW309 = '7aa1b55ff7477af2a2d9d2fd0df3301fecf08a6d37613532d800c5c5ae6b8ba9'
OUTCOMES309 = 'ddb960423763a2df75ec6f2a6321fd0ecee47f684d3ec42f0386a110daf8d8c5'
STEPS309 = {
    162885778326: ('Test package contracts', *REQUIRED[162722977433][1],
                   'Run actions/upload-artifact@cf430e030ddbb5b0abf93d22962f4752f3646cd9'),
    162890781091: REQUIRED[162728446755][1],
    162888196222: REQUIRED[162726859743][1],
    162885778384: REQUIRED[162722977411][1],
    162886008719: REQUIRED[162723193385][1],
}


def verify_bridge(r, branch, count):
    n, head, base = r['pr'], r['head'], r['base']
    pr = api(f'pulls/{n}')
    require(pr['number'] == n and pr['merged'] and pr['merge_commit_sha'] == r['merge']
            and version_pr.owner(pr['user']) and version_pr.owner(pr['merged_by'])
            and pr['base']['ref'] == 'main' and pr['head']['ref'] == branch
            and pr['base']['sha'] == base and pr['head']['sha'] == head
            and pr['base']['repo']['id'] == pr['head']['repo']['id'] == version_pr.RID)
    reviews = api(f'pulls/{n}/reviews?per_page=100')
    require(len(reviews) < 100)
    version_pr.independent(pr, head, reviews)
    for key in ('merge', 'tested'):
        c = api('git/commits/' + r[key])
        require(c['sha'] == r[key] and c['tree']['sha'] == r['tree']
                and [p['sha'] for p in c['parents']] == [base, head]
                and (key == 'tested' or c['verification']['verified']))
    page = api('actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=' + head + '&per_page=100')
    require(page['total_count'] == len(page['workflow_runs']) == 1)
    run, = page['workflow_runs']
    require(run['id'] == r['checks'] and run['head_sha'] == head and run['head_branch'] == branch
            and run['run_attempt'] == 1 and run['workflow_id'] == 464187055
            and run['repository']['id'] == run['head_repository']['id'] == version_pr.RID
            and run['event'] == 'pull_request' and run['path'] == '.github/workflows/pr-gate.yml'
            and all(version_pr.owner(run[k]) for k in ('actor', 'triggering_actor'))
            and run['display_title'] == f"verify #{n} main {base} {r['tested']} {count} hosted")
    suite = api('check-suites/' + str(run['check_suite_id']))
    require(suite['head_sha'] == head and suite['app']['id'] == 15368)
    page = api(f"actions/runs/{r['checks']}/attempts/1/jobs?per_page=100")
    jobs = page['jobs']
    require(page['total_count'] == len(jobs) and all(
        j['run_id'] == r['checks'] and j['run_attempt'] == 1 and j['head_sha'] == head for j in jobs))
    return run, jobs


def verify_309():
    run, jobs = verify_bridge(PR309, 'luckievan/web-2120-evidence', 6)
    require(run['check_suite_id'] == 142350581035 and run['status'] == 'completed'
            and run['conclusion'] == 'cancelled' and len(jobs) == 54 and jobs_digest(jobs) == OUTCOMES309
            and all(j['status'] == 'completed' for j in jobs))
    for number, labels in STEPS309.items():
        job, = [j for j in jobs if j['id'] == number]
        require(job['status'] == 'completed' and job['conclusion'] == 'success')
        for label in labels:
            step, = [s for s in job['steps'] if s['name'] == label and
                     (not label.startswith('Run actions/upload-artifact') or s['number'] == 26)]
            require(step['conclusion'] == 'success')


def verify_tools(r, control):
    require(set(r) == set(PR309) and type(r['pr']) is int and r['pr'] > 309 and r['base'] == CONTROL
            and r['merge'] == control and type(r['checks']) is int and r['checks'] > 0
            and all(re.fullmatch('[a-f0-9]{40}', r[k]) for k in ('tested', 'tree', 'head')))
    _, jobs = verify_bridge(r, 'luckievan/web-2120-control-proof', 3)
    # The three-file tool change is qualified by its own applicable jobs.
    # Cancellation of unrelated platforms can fail pr-gate. Never substitute
    # that aggregate (or a successful run) for the required tool evidence.
    for job in jobs:
        if job['name'] != 'pr-gate':
            require(job['conclusion'] in (None, 'success', 'skipped', 'cancelled'))
    for name in ('classify', 'ci', 'docs', 'admission-fixtures', 'release'):
        job, = [j for j in jobs if j['name'] == name]
        require(job['status'] == 'completed' and job['conclusion'] == 'success')
        if name == 'release':
            for label in STEPS309[162886008719]:
                step, = [s for s in job['steps'] if s['name'] == label]
                require(step['conclusion'] == 'success')


def verify_control(control):
    def git(*args):
        return subprocess.check_output(['git', '-C', 'out/web-control', *args], text=True).strip()
    require(git('rev-parse', 'HEAD') == control and git('rev-parse', 'HEAD^1') == CONTROL)
    paths = set(git('diff', '--name-only', 'HEAD^1', 'HEAD').splitlines())
    require(paths == {'tools/release/web_2120.py', 'tools/release/tests/test_web_2120.py',
                      'docs/sdk-version-pr.md'})
    require(not git('status', '--porcelain'))


def verify_record(c, control, record):
    extra = record.pop('continuation')
    proof = extra['review']
    require(extra['instruction'] == INSTRUCTION and re.fullmatch('[a-f0-9]{64}', proof)
            and proof not in record['evidence'].values() and proof != INSTRUCTION)
    require(proof != REVIEW309 and extra == dict(instruction=INSTRUCTION, review=proof,
            controlPR=extra['controlPR'], prior=dict(instruction=OWNER309, review=REVIEW309, controlPR=PR309)))
    verify_tools(extra['controlPR'], control)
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
    verify_309()
    if mode == 'approved':
        verify_record(c, control, json.loads(os.environ['WEB_AUTHORIZATION']))
    require(api('branches/main')['commit']['sha'] == control
            and api('branches/web-release%2F' + w.VERSION)['commit']['sha'] == SDK)


if __name__ == '__main__':
    main(sys.argv[1])
