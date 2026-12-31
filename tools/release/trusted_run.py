"""Read-only producer admission for the prospective automatic release path.

Invoke only from the reviewed reusable workflow checked out at its control SHA.
The caller supplies authenticated GitHub API responses and the actual runner
identity, not arbitrary PR or repository input. No credentials are returned.
"""
from tools.release import candidate_refs
import hashlib
import json
import re
import time

from tools.release import github_read, recovery_state, retry_event, tag_admission, version_release


class AdmissionReadFailure(ValueError):
    def __init__(self, stage, kind):
        self.stage, self.kind = stage, kind
        super().__init__('Release producer read failed')

HOSTS = {'windows': (464, 'windows-ci-01', 'windows-build-signing',
                     {'self-hosted', 'Windows', 'X64', 'build', 'windows-ci-01'},
                     'sdk / Build and verify windows'),
         'apple': (666, 'mac-ci-arm64-03-Gin', 'Default',
                   {'self-hosted', 'macOS', 'ARM64', 'mac-ci-arm64-03'},
                   'sdk / native-sdk / native (apple)')}


HOSTED = {
    'web': ('sdk / Build and verify web', 'sdk-execute.yml'),
    'protocol': ('sdk / protocol-candidate', 'sdk-execute.yml'),
    'regression': ('sdk / full-regression / admit', 'main-regression.yml'),
    'owner': ('sdk / mac-owner / hosted', 'sdk-route.yml'),
    'g0': ('sdk / release-conformance / hosted', 'sdk-route.yml'),
    'config': ('sdk / credentials', 'sdk-execute.yml'),
    'identity': ('sdk / identity', 'sdk-execute.yml'),
    'source': ('sdk / source-auto / verify', 'release-source-auto.yml'),
    'native-source': ('sdk / native-sdk / source-auto / verify', 'release-native-source-auto.yml'),
    'handoff': ('sdk / Check release delivery', 'sdk-execute.yml'),
    'verify': ('sdk / verify-release', 'sdk-execute.yml'),
    'publisher': ('sdk / Publish verified GitHub release', 'sdk-execute.yml'),
    'notify': ('sdk / Notify verified release', 'sdk-execute.yml'),
}


def ancestor(api, sha, main):
    if sha == main:
        return True
    comparison = api('compare/' + sha + '...' + main + '?per_page=1')
    return (comparison['status'] == 'ahead' and comparison['base_commit']['sha'] == sha
            and comparison['merge_base_commit']['sha'] == sha)


def admit(event, role, *, api, sleep=time.sleep):
    raw_api = api
    def read(stage, path):
        try:
            for attempt in range(3):
                try:
                    return raw_api(path)
                except (github_read.GitHubTransportError, github_read.GitHubTransientError):
                    if attempt == 2:
                        raise
                    sleep(0.5 * (attempt + 1))
        except (github_read.GitHubPermissionError, github_read.GitHubTransportError,
                github_read.GitHubResponseError) as error:
            kind = ('permission' if isinstance(error, github_read.GitHubPermissionError) else
                    'transport' if isinstance(error, github_read.GitHubTransportError) else 'response')
            raise AdmissionReadFailure(stage, kind) from None
    try:
        sha, ref, actor = event['sha'], event['ref'], event['actor']
        retry_event.validate(event['event'], sha, event.get('dispatch_inputs'))
        control = event['control_sha']
        if (role not in HOSTS and role not in HOSTED or event['repository'] != tag_admission.REPOSITORY
                or type(event['repository_id']) is not int or event['repository_id'] != tag_admission.REPOSITORY_ID
                or event['event'] not in ('push', 'workflow_dispatch') or event['deleted'] is not False
                or event['forced'] is not False or not isinstance(sha, str) or not re.fullmatch(tag_admission.SHA, sha)
                or not isinstance(control, str) or not re.fullmatch(tag_admission.SHA, control)
                or not isinstance(ref, str) or not candidate_refs.full_ref(ref)
                or event['workflow_sha'] != sha
                or event['workflow_ref'] != tag_admission.REPOSITORY + '/.github/workflows/sdk-preview-release.yml@' + ref
                or not (event['control_ref'] == tag_admission.REPOSITORY + '/.github/workflows/' +
                        ('sdk-execute.yml' if role == 'windows' else 'rn-execute.yml' if role == 'apple'
                         else HOSTED[role][1]) + '@refs/heads/main'
                        or (role in ('publisher', 'notify') and control == sha
                            and event['control_ref'] == event['workflow_ref']))
                or type(event['actor_id']) is not int
                or type(event['run_id']) is not int or event['run_id'] < 1
                or type(event['attempt']) is not int or event['attempt'] < 1
                or type(event['build']) is not int or event['build'] < 1):
            raise ValueError('Untrusted release producer context')
        for poll in range(3):
            run = read('run', 'actions/runs/' + str(event['run_id']))
            if run.get('status') != 'queued' or poll == 2:
                break
            sleep(1)
        if (run['id'] != event['run_id'] or run['run_attempt'] != event['attempt']
                or run['run_number'] != event['build'] or run['head_sha'] != sha
                or run['head_branch'] != ref.removeprefix('refs/tags/') or run['event'] != event['event']
                or run['path'] != '.github/workflows/sdk-preview-release.yml' or run['status'] not in ('queued', 'in_progress')
                or run['repository']['id'] != tag_admission.REPOSITORY_ID
                or run['head_repository']['id'] != tag_admission.REPOSITORY_ID
                or run['actor']['id'] != event['actor_id']
                or run['actor']['login'] != actor or run['triggering_actor']['login'] != event['triggering_actor']):
            raise ValueError('Untrusted release run')
        version_release.run_actors(lambda path: read('actors', path), event, run)
        source_api = lambda path: read('source', path)
        main = source_api('branches/main')['commit']['sha']
        if not re.fullmatch(tag_admission.SHA, main) or not ancestor(source_api, sha, main) or not ancestor(source_api, control, main):
            raise ValueError('Release or control is outside main')
        tag = ref.removeprefix('refs/tags/')
        obj = read('tag', 'git/ref/tags/' + tag)['object']
        if obj['type'] != 'tag' or not re.fullmatch(tag_admission.SHA, obj['sha']):
            raise ValueError('Annotated release tag required')
        target = read('tag', 'git/tags/' + obj['sha'])
        if target['tag'] != tag or target['object']['type'] != 'commit' or target['object']['sha'] != sha:
            raise ValueError('Release tag changed')
        if '-rc.' in tag:
            if event['event'] != 'push' or event['attempt'] != 1 or role in ('publisher', 'notify'):
                raise ValueError('Unexpected candidate operation')
            candidate_refs.selected(source_api, tag, sha)
        job_name = HOSTS[role][4] if role in HOSTS else HOSTED[role][0]
        for poll in range(3):
            try:
                jobs = recovery_state.items(lambda path: read('jobs', path), f"actions/runs/{event['run_id']}/attempts/{event['attempt']}/jobs", 'jobs')
            except AdmissionReadFailure:
                raise
            except ValueError:
                if poll == 2:
                    raise
                sleep(1)
                continue
            matching = [job for job in jobs if job.get('name') == job_name and job.get('status') == 'in_progress']
            if (len(matching) == 1 and matching[0].get('runner_id')) or poll == 2:
                break
            if len(matching) > 1:
                raise ValueError('Ambiguous producer assignment')
            sleep(1)
        admission = [job for job in jobs if job['name'] == 'shadow-admission / admission']
        if (len(admission) != 1 or admission[0]['status'] != 'completed' or admission[0]['conclusion'] != 'success'
                or admission[0]['run_id'] != event['run_id'] or admission[0]['run_attempt'] != event['attempt']
                or admission[0]['head_sha'] != sha):
            raise ValueError('Missing trusted tag admission')
        step = [item for item in admission[0]['steps'] if item['name'] == 'Verify read-only tag admission']
        if len(step) != 1 or step[0]['status'] != 'completed' or step[0]['conclusion'] != 'success':
            raise ValueError('Missing trusted tag admission step')
        assigned = [job for job in jobs if job['name'] == job_name and job['status'] == 'in_progress']
        if (len(assigned) != 1 or assigned[0]['run_id'] != event['run_id']
                or assigned[0]['run_attempt'] != event['attempt'] or assigned[0]['head_sha'] != sha
                or assigned[0]['runner_name'] != event['runner_name']):
            raise ValueError('Untrusted producer assignment')
        if role in HOSTS:
            runner_id, runner_name, group, labels, _ = HOSTS[role]
            group_ok = (type(assigned[0].get('runner_group_id')) is int and assigned[0].get('runner_group_id') == 1 and
                        assigned[0].get('runner_group_name') in ('default', 'Default')) if role == 'apple' else assigned[0].get('runner_group_name') == group
            if ((assigned[0]['runner_id'], assigned[0]['runner_name']) != (runner_id, runner_name)
                    or not group_ok or not labels <= set(assigned[0]['labels'])):
                raise ValueError('Unexpected local runner')
        elif (event['runner_environment'] != 'github-hosted' or event['runner_os'] != 'Linux'
                or event['runner_arch'] != 'X64' or assigned[0]['runner_group_name'] != 'GitHub Actions'
                or type(assigned[0]['runner_id']) is not int or assigned[0]['runner_id'] < 1
                or 'ubuntu-24.04' not in assigned[0]['labels']):
            raise ValueError('Unexpected hosted runner')
        return dict(run=event['run_id'], attempt=event['attempt'], sha=sha, ref=ref, build=event['build'])
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Missing release producer evidence') from error


def event_from_environment(environ):
    import json
    from pathlib import Path
    payload = json.loads(Path(environ['GITHUB_EVENT_PATH']).read_text(encoding='utf-8'))
    if environ['GITHUB_EVENT_NAME'] == 'push' and ('deleted' not in payload or 'forced' not in payload):
        raise ValueError('Incomplete push event')
    retry_event.validate(environ['GITHUB_EVENT_NAME'], environ['GITHUB_SHA'], payload.get('inputs'))
    event = dict(repository=environ['GITHUB_REPOSITORY'], repository_id=int(environ['GITHUB_REPOSITORY_ID']),
                event=environ['GITHUB_EVENT_NAME'], deleted=payload.get('deleted', False),
                forced=payload.get('forced', False), sha=environ['GITHUB_SHA'], ref=environ['GITHUB_REF'],
                workflow_sha=environ['GITHUB_WORKFLOW_SHA'], workflow_ref=environ['GITHUB_WORKFLOW_REF'],
                control_sha=environ['CONTROL_SHA'], control_ref=environ['CONTROL_REF'],
                actor=environ['GITHUB_ACTOR'], actor_id=int(environ['GITHUB_ACTOR_ID']),
                triggering_actor=environ['GITHUB_TRIGGERING_ACTOR'], run_id=int(environ['GITHUB_RUN_ID']),
                attempt=int(environ['GITHUB_RUN_ATTEMPT']), build=int(environ['GITHUB_RUN_NUMBER']),
                runner_name=environ['RUNNER_NAME'], runner_environment=environ['RUNNER_ENVIRONMENT'],
                runner_os=environ['RUNNER_OS'], runner_arch=environ['RUNNER_ARCH'])
    if environ['GITHUB_EVENT_NAME'] == 'workflow_dispatch':
        event['dispatch_inputs'] = payload['inputs']
    return event



# Only fixed diagnostics may escape; API exceptions can contain sensitive data.
SAFE_FAILURE_STAGES = {
    'Untrusted release producer context': 'context',
    'Untrusted release run': 'run-metadata',
    'Release or control is outside main': 'source-ancestry',
    'Annotated release tag required': 'tag',
    'Release tag changed': 'tag',
    'Missing trusted tag admission': 'admission',
    'Missing trusted tag admission step': 'admission',
    'Ambiguous producer assignment': 'assignment',
    'Untrusted producer assignment': 'assignment',
    'Unexpected local runner': 'runner',
    'Unexpected hosted runner': 'runner',
}


def safe_failure(error):
    if isinstance(error, AdmissionReadFailure) and error.stage in ('run', 'actors', 'source', 'tag', 'jobs') and error.kind in ('permission', 'transport', 'response'):
        return 'Release producer admission failed at read-' + error.stage + '-' + error.kind
    stage = SAFE_FAILURE_STAGES.get(str(error), 'source-or-api') if isinstance(error, ValueError) else 'source-or-api'
    return 'Release producer admission failed at ' + stage


def handoff_proof(event, role):
    # This digest binds the context. Its authority is the successful same-job
    # admission step output, never a repository variable or a caller input.
    data = json.dumps([role, event], sort_keys=True, separators=(',', ':'))
    return hashlib.sha256(data.encode()).hexdigest()


def main(role, environ):
    from tools.release.github_read import GitHubRead
    event = event_from_environment(environ)
    reader = GitHubRead(environ['GH_TOKEN'])
    proof = admit(event, role, api=reader.api)
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as stream:
            if role in ('protocol', 'web', 'verify') and '-rc.' in event['ref']:
                print('handoff_proof=' + handoff_proof(event, role), file=stream)
            print('producer_proof=' + json.dumps(proof, sort_keys=True, separators=(',', ':')), file=stream)
    print('Verified release producer and assignment')


if __name__ == '__main__':
    import os
    import sys
    if len(sys.argv) != 2 or sys.argv[1] not in (HOSTS | HOSTED):
        sys.exit('Expected a release producer role')
    try:
        main(sys.argv[1], os.environ)
    except Exception as error:
        sys.exit(safe_failure(error))
