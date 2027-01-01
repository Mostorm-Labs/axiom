"""Shared immutable Git operations and the local administrator recovery entry."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time
import zipfile

from tools.release import (batch_manifest, candidate_binding, candidate_refs, candidate_run, candidate_state,
                           promotion_check, recovery_state, registry_preflight, trusted_run, version_release)
from tools.release.candidate_run import require

REPO = 'Mostorm-Labs/axiom'
REMOTE = 'https://github.com/' + REPO + '.git'


def read(path):
    # A lost API response is safe to retry only for these GETs. Never print a storage redirect.
    for attempt in range(3):
        try:
            return subprocess.check_output(['gh','api','--method','GET','repos/'+REPO+'/'+path],
                                           stderr=subprocess.PIPE)
        except subprocess.CalledProcessError as error:
            transient = (b'EOF', b'i/o timeout', b'connection reset by peer', b'TLS handshake timeout')
            if attempt == 2 or not any(code in (error.stderr or b'') for code in transient):
                raise ValueError('GitHub metadata read failed') from None
            time.sleep(2**attempt)


def api(path):
    return json.loads(read(path))


def download(item):
    meta = api(f'actions/artifacts/{item}')
    require(meta['id'] == item and meta['name'] == batch_manifest.artifact_name(1)
            and 0 < meta['size_in_bytes'] < 1024**2)
    return read(f'actions/artifacts/{item}/zip')


def verify_packet(item, expected=None):
    with tempfile.TemporaryFile() as out:
        subprocess.run(['gh','api',f"repos/{REPO}/actions/artifacts/{item['id']}/zip"],stdout=out,stderr=subprocess.PIPE,check=True)
        out.seek(0)
        require('sha256:'+hashlib.file_digest(out,'sha256').hexdigest() == item['digest'])
        out.seek(0)
        with zipfile.ZipFile(out) as archive:
            if expected is not None:
                from tools.release.approved_artifact import verify
                return verify(archive, expected)
            require(archive.namelist() == ['sealed.age'] and archive.testzip() is None)
            with archive.open('sealed.age') as sealed:
                require(sealed.readline(80) == b'age-encryption.org/v1\n')


def protected(api, names):
    rules = recovery_state.items(api, 'rulesets?includes_parents=false')
    active = [api('rulesets/'+str(row['id'])) for row in rules
              if row['target']=='tag' and row['enforcement']=='active']
    for name in names:
        patterns = {name}
        if name.startswith('axiom-slot-'):
            patterns.add('axiom-slot-*')
        else:
            prefix = 'web-v' if name.startswith('web-v') else 'v'
            patterns.update([prefix+'*', prefix+'*.*.*'])
            if '-rc.' in name:
                patterns.update([prefix+'*-rc.*',prefix+'*.*.*-rc.*',name.split('-rc.')[0]+'-rc.*'])
        create, deny = False, set()
        for rule in active:
            match = rule['conditions']['ref_name']
            if match['exclude'] or not any('refs/tags/'+p in match['include'] for p in patterns):
                continue
            kinds = {r['type'] for r in rule['rules']}
            if not rule['bypass_actors']:
                deny.update(kinds)
            if 'creation' in kinds and rule['bypass_actors'] == [
                    dict(actor_type='RepositoryRole',actor_id=5,bypass_mode='always')]:
                create = True
        if not create or not {'deletion','update'} <= deny:
            raise ValueError('Missing administrator creation or immutable rule for ' + name)


def push_pair(remote, sha, name, message, decision, *, cwd=None, token=None):
    """An append-only slot is consumed by either the next candidate or promotion."""
    refs = []
    env = None
    if token is not None:
        require(remote == REMOTE and token)
        env = dict(PATH=os.environ['PATH'], HOME=os.environ['HOME'], GIT_TERMINAL_PROMPT='0',
                   GIT_COMMITTER_NAME='Axiom release', GIT_COMMITTER_EMAIL='release@users.noreply.github.com')
    for label, body in ((name, message), (candidate_refs.slot(decision), decision.encode())):
        tagger = subprocess.check_output(['git','var','GIT_COMMITTER_IDENT'],cwd=cwd,text=True,env=env).strip()
        data = f'object {sha}\ntype commit\ntag {label}\ntagger {tagger}\n\n{body}\n'
        oid = subprocess.check_output(['git','mktag'],cwd=cwd,input=data,text=True,env=env).strip()
        refs.append(oid+':refs/tags/'+label)
    # No fallback to sequential pushes, no forced ref replacement. A lost response
    # is reconciled by a fresh read of both immutable tags on the next invocation.
    if env is not None:
        env['GH_TOKEN'] = token
    subprocess.run(['git','-c','credential.helper=','-c','credential.https://github.com.helper=!gh auth git-credential',
                    'push','--atomic','--no-follow-tags',remote,*refs],cwd=cwd,check=True,env=env)


def delivery_workflow(scope):
    require(scope in ('full', 'web'))
    return 'release-recovery.yml' if scope == 'full' else 'web-delivery.yml'


def observe_push(api, decision, user, *, sleep=time.sleep):
    """Wait for GitHub to actually start the intended workflow. Never redispatch a lost push."""
    full = decision.scope == 'full'
    if decision.phase == 'candidate':
        name, workflow = decision.candidate, 'sdk-preview-release.yml'
        job_name = 'shadow-admission / admission' if full else 'web-candidate / Admit Web candidate'
    else:
        name, workflow = candidate_refs.public_name(decision.candidate), delivery_workflow(decision.scope)
        job_name = 'Resume same-batch publication' if full else 'Publish Web candidate'
    path = f'actions/workflows/{workflow}/runs?event=push&head_sha={decision.sha}'
    for _ in range(36):
        runs = [r for r in recovery_state.items(api, path, 'workflow_runs') if r['head_branch'] == name]
        require(len(runs) <= 1)
        if runs:
            run, = runs
            require(run['event'] == 'push' and run['path'] == '.github/workflows/'+workflow
                    and run['run_attempt'] == 1 and run['head_sha'] == decision.sha
                    and run['repository']['id'] == run['head_repository']['id'] == 1306396623
                    and all((run[k]['id'], run[k]['login']) == (user['id'], user['login'])
                            for k in ('actor', 'triggering_actor')))
            jobs = recovery_state.items(api, f"actions/runs/{run['id']}/attempts/1/jobs", 'jobs')
            selected = [j for j in jobs if j['name'] == job_name]
            require(len(selected) <= 1)
            if selected:
                job, = selected
                require(job['run_id'] == run['id'] and job['run_attempt'] == 1 and job['head_sha'] == decision.sha)
                if (job['status'] == 'in_progress' or job['conclusion'] == 'success'):
                    require(job['runner_group_name'] == 'GitHub Actions' and 'ubuntu-24.04' in job['labels']
                            and run['status'] in ('in_progress', 'completed')
                            and run['conclusion'] in (None, 'success'))
                    print(f"Started {workflow} for {name}: https://github.com/{REPO}/actions/runs/{run['id']}")
                    return run['id']
                require(job['status'] != 'completed')
            require(run['status'] != 'completed')
        sleep(5)
    raise ValueError(f'{name} exists but {workflow} start is unconfirmed. Inspect the push before recovery.')


def coordinates(sha, version, scope):
    packages = registry_preflight.coordinates_at(sha)
    if scope == 'web':
        packages = {registry_preflight.WEB:packages[registry_preflight.WEB]}
    if not os.getenv('NODE_AUTH_TOKEN'):
        # Read only the exact private registry entry. Never pass it to Git or gh.
        config = Path.home()/'.npmrc'
        token, = re.findall(r'^//npm\.nearhub\.cc/:_authToken=([!-~]+)$',config.read_text(),re.M)
        require(not token.startswith('$'))
        os.environ['NODE_AUTH_TOKEN'] = token
    try:
        states = registry_preflight.check_auto(packages)
    finally:
        os.environ.pop('NODE_AUTH_TOKEN',None)
    candidate_refs.unoccupied(packages,states,recovery_state.items(api,'releases'),version,web=scope=='web')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation',choices=['candidate','promote','resume'])
    parser.add_argument('name', help='Exact candidate, e.g. v2.12.7-rc.1 or web-v2.13.0-rc.1')
    parser.add_argument('--sha',help='Main revision for candidate creation, defaults to current main')
    parser.add_argument('--verification-run', type=int, help='Reuse this exact hosted verification for promote')
    args = parser.parse_args()
    require(args.verification_run is None or args.operation == 'promote')
    name = args.name
    scope, version, number = candidate_binding.parse_candidate(name)
    require(not os.getenv('GITHUB_ACTIONS') and (not args.sha or args.operation=='candidate'))
    user = json.loads(subprocess.check_output(['gh','api','user']))
    version_release.maintainer(api,user)
    require(api('collaborators/'+user['login']+'/permission')['permission']=='admin')
    main_ref = api('branches/main')
    require(main_ref['protected'] is True)
    main_sha = main_ref['commit']['sha']
    tags, formal = candidate_refs.inventory(api,version)
    public = candidate_refs.public_name(name)
    sha = args.sha or main_sha
    if args.operation!='candidate' or name in tags:
        sha, _ = candidate_refs.annotated(api,name,args.sha)
    require(re.fullmatch('[0-9a-f]{40}',sha) and trusted_run.ancestor(api,sha,main_sha))
    require(subprocess.check_output(['git','--no-replace-objects','rev-parse',sha+'^{commit}'],text=True).strip()==sha)
    source = json.loads(subprocess.check_output(['git','--no-replace-objects','show',sha+':sdk/version.json']))
    require(source['version']==version and source['buildNumber']==0)
    # Refuse pre-migration snapshots that still route arbitrary v* pushes to publish.
    wrapper = subprocess.check_output(['git','--no-replace-objects','show',
                                       sha+':.github/workflows/sdk-preview-release.yml'],text=True)
    require('  candidate-complete:\n' in wrapper and '  publish-auto:\n' not in wrapper)
    current = candidate_state.State(version,scope,name,sha,'candidate')
    protected(api,[name,public,candidate_refs.slot(current),f'axiom-slot-{version}-{number+1}'])
    if formal:
        require(formal == {public})
        winner = candidate_refs.promoted(api,public,sha)
        require(winner.candidate == name)
        print(f'{public} is bound to run {winner.run}/{winner.attempt}, Build {winner.build}')
        if args.operation == 'resume':
            resume(winner)
        return
    if args.operation == 'candidate':
        if name in tags:
            candidate_refs.selected(api,name,sha)
            print('Existing candidate retained:',name)
            return
        previous = None
        if number > 1:
            prior_name = public+'-rc.'+str(number-1)
            prior_sha, _ = candidate_refs.annotated(api,prior_name)
            previous = candidate_refs.selected(api,prior_name,prior_sha)
            old = candidate_run.original(api,prior_name,prior_sha)
            require(old['conclusion'] in ('failure','cancelled','timed_out'))
            require(trusted_run.ancestor(api, prior_sha, sha))
        else:
            require(not tags)
        from tools.release import changelist
        changelist.check_candidate(sha, version, scope, previous)
        decision, _ = candidate_state.next_candidate(previous,name,sha,prior_failed=previous is not None)
        coordinates(sha,version,scope)
        push_pair(REMOTE,sha,name,decision.encode(),decision)
        candidate_refs.selected(api,name,sha)
        observe_push(api,decision,user)
        print('Candidate created:',name,sha)
        return
    require(args.operation=='promote')
    check = args.verification_run
    if check is None:
        check = promotion_check.dispatch(REPO, name, sha, main_sha)
    value = promotion_check.verify(api, download, user, name, sha, main_sha, check)
    decision, _ = candidate_state.promote(current,value)
    coordinates(sha,version,scope)
    candidate_refs.selected(api,name,sha)
    push_pair(REMOTE,sha,public,value.annotation(),decision)
    require(candidate_refs.promoted(api,public,sha)==value)
    observe_push(api,decision,user)
    print('Promoted',name,'to',public,'Build',value.build)


def resume(value):
    tag = candidate_refs.public_name(value.candidate)
    workflow = delivery_workflow(value.scope)
    runs = recovery_state.items(api,'actions/workflows/'+workflow+'/runs?event=push&head_sha='+value.sha,
                                'workflow_runs')
    relevant = [r for r in runs if r['head_branch']==tag and r['head_sha']==value.sha]
    require(len(relevant) <= 1)
    if not relevant or any(r['status']!='completed' or r['conclusion']=='success' for r in relevant):
        print('No failed delivery to resume. Check the formal tag run before retrying.')
        return
    # The workflow reads the binding from the protected tag on each attempt.
    run, = relevant
    require(run['event'] == 'push' and run['path'] == '.github/workflows/'+workflow)
    subprocess.run(['gh','run','rerun',str(run['id']),'--repo',REPO],check=True)


if __name__ == '__main__':
    main()
