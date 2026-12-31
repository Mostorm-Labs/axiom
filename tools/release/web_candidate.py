"""Web-only candidate, original tarball delivery and at-most-once receipt."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from tools.ci import version_scope
from tools.release import (candidate_binding, candidate_npm, candidate_refs, candidate_run,
    github_read, notification_status, recovery_state, registry_preflight, tag_admission, trusted_run,
    version_release, web_formal, web_notice, wecom_release)
from tools.release.candidate_run import require


def authenticate(e, api, *, candidate):
    name, sha = e['GITHUB_REF_NAME'], e['GITHUB_SHA']
    workflow = candidate_run.WORKFLOW if candidate else '.github/workflows/web-delivery.yml'
    run_id, attempt = int(e['GITHUB_RUN_ID']), int(e['GITHUB_RUN_ATTEMPT'])
    payload = json.loads(Path(e['GITHUB_EVENT_PATH']).read_text())
    require(e['GITHUB_REPOSITORY']==tag_admission.REPOSITORY and e['GITHUB_REPOSITORY_ID']=='1306396623'
            and e['GITHUB_REF_PROTECTED']=='true' and e['GITHUB_REF']=='refs/tags/'+name
            and e['GITHUB_WORKFLOW_REF']==tag_admission.REPOSITORY+'/'+workflow+'@'+e['GITHUB_REF']
            and e['GITHUB_WORKFLOW_SHA']==sha and e['RUNNER_ENVIRONMENT']=='github-hosted'
            and e['RUNNER_OS']=='Linux' and e['RUNNER_ARCH']=='X64' and re.fullmatch(tag_admission.SHA,sha)
            and e['GITHUB_EVENT_NAME']=='push' and payload.get('created') is True
            and payload.get('deleted') is False and payload.get('forced') is False)
    run = api('actions/runs/'+str(run_id))
    main = api('branches/main')
    require(main['protected'] is True and trusted_run.ancestor(api,sha,main['commit']['sha'])
            and run['id']==run_id and run['run_attempt']==attempt and run['head_sha']==sha
            and run['head_branch']==name and run['run_number']==int(e['GITHUB_RUN_NUMBER'])
            and run['status']=='in_progress' and run['path']==workflow and run['event']=='push'
            and run['repository']['id']==run['head_repository']['id']==1306396623)
    version_release.run_actors(api,dict(actor=e['GITHUB_ACTOR'],actor_id=int(e['GITHUB_ACTOR_ID']),
                                       triggering_actor=e['GITHUB_TRIGGERING_ACTOR']),run)
    require(subprocess.check_output(['git','rev-parse','HEAD'],text=True).strip()==sha)
    version_scope.validate_checkout()
    ver = json.loads(Path('sdk/version.json').read_text())['version']
    if candidate:
        scope,version,_ = candidate_binding.parse_candidate(name)
        require(scope=='web' and ver==version and attempt==1 and e['GITHUB_JOB'] in ('web','admit'))
        candidate_refs.selected(api,name,sha)
        return dict(version=ver,sha=sha,build=str(run['run_number']),run=str(run_id))
    require(name=='web-v'+ver and e['GITHUB_JOB'] in ('deliver','notify'))
    return candidate_refs.promoted(api,name,sha)


def main(e, role):
    reader = github_read.GitHubRead(e['GH_TOKEN'])
    if role in ('admit','check'):
        c = authenticate(e,reader.api,candidate=True)
        if role=='admit':
            for env in ('axiom-release-preflight','axiom-release-publish','axiom-release-notify'):
                policies = reader.api('environments/'+env+'/deployment-branch-policies?per_page=100')
                tag_admission.protected_environment(reader.api('environments/'+env),policies,env)
                require({'type':'tag','name':'web-v*'} in [
                    {'type':p['type'],'name':p['name']} for p in policies['branch_policies']])
            web_formal.available(c['version'])
            require(not any(r['tag_name'] in ('v'+c['version'],'web-v'+c['version'])
                            for r in recovery_state.items(reader.api,'releases')))
        else:
            require(e['AXIOM_BUILD_NUMBER']==c['build'])
        return
    if role=='prepare':
        # This step runs without registry, GitHub or notification credentials.
        raise ValueError('Use the credential-free prepare entry')
    require(role in ('deliver','notify') and role==e['GITHUB_JOB'])
    value = authenticate(e,reader.api,candidate=False)
    value, files, packets = candidate_run.inspect(reader.api,reader.artifact,value.candidate,value.sha,promotion=value)
    if role=='deliver':
        with tempfile.TemporaryDirectory() as tmp:
            candidate_npm.publish_web(value,files,packets['npm'],Path(tmp),api=reader.api)
        print('Verified original Web candidate',value.version,value.build,value.run)
        return
    run = reader.api('actions/runs/'+e['GITHUB_RUN_ID'])
    jobs = recovery_state.items(reader.api,f"actions/runs/{run['id']}/attempts/{run['run_attempt']}/jobs",'jobs')
    candidate_run.job_success(jobs,'Publish Web candidate',['Publish and read back original Web package'],run)
    identity = dict(run=value.run,version=value.version,sha=value.sha,build=value.build)
    store = notification_status.NotificationStatus(e['GH_TOKEN'],value.sha,value.run)
    message = web_notice.message(identity)
    key = e['WECOM_ROBOTS_KEY']
    require(re.fullmatch('[A-Za-z0-9_-]+',key))
    print(web_notice.deliver(identity,store,'notify',lambda:wecom_release.send_message(key,message)))


if __name__=='__main__':
    try:
        if sys.argv[1:] == ['prepare']:
            scope,version,_ = candidate_binding.parse_candidate(os.environ['GITHUB_REF_NAME'])
            require(scope=='web' and os.environ['GITHUB_JOB']=='web')
            web_formal.prepare(dict(sha=os.environ['GITHUB_SHA'],version=version,run=os.environ['GITHUB_RUN_ID'],
                                    build=os.environ['GITHUB_RUN_NUMBER']))
        else:
            main(os.environ,sys.argv[1])
    except Exception:
        sys.exit('Web candidate verification or delivery failed. Check the original batch and durable receipt.')
