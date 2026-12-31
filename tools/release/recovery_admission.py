"""Authenticate a main-only recovery job and its original verified batch.

This read-only module does not transfer credentials, download artifacts or
publish. A caller must still restore and verify the original immutable bytes.
"""
import json
import os
from pathlib import Path
import re

from tools.release import candidate_refs, recovery_state, round_evidence, tag_admission, trusted_run, version_release


def collect(event, *, api, role='resume'):
    try:
        if role not in ('resume', 'notify', 'notify-only'):
            raise ValueError('Invalid recovery role')
        repo = tag_admission.REPOSITORY
        control, sha, ref = event['control_sha'], event['sha'], event['tag_ref']
        push = event['event'] == 'push'
        control_ref = ref if push else 'refs/heads/main'
        if (event['repository'] != repo or event['repository_id'] != tag_admission.REPOSITORY_ID
                or event['event'] not in ('push','workflow_dispatch') or event['ref'] != control_ref
                or (push and (control != sha or role=='notify-only'))
                or event['workflow_ref'] != repo + '/.github/workflows/release-recovery.yml@' + control_ref
                or event['workflow_sha'] != control or not re.fullmatch(tag_admission.SHA, control)
                or not re.fullmatch(tag_admission.SHA, sha)
                or not re.fullmatch('refs/tags/v' + tag_admission.SEMVER, ref)
                or type(event['run_id']) is not int or event['run_id'] < 1
                or type(event['source_run']) is not int or event['source_run'] < 1
                or type(event['source_attempt']) is not int or event['source_attempt'] < 1
                or event['run_id'] == event['source_run'] or type(event['attempt']) is not int
                or event['attempt'] < 1
                or type(event['actor_id']) is not int or event['actor_id'] < 1):
            raise ValueError('Untrusted recovery invocation')
        main = api('branches/main')['commit']['sha']
        if (not isinstance(main, str) or not re.fullmatch(tag_admission.SHA, main)
                or not trusted_run.ancestor(api, control, main) or not trusted_run.ancestor(api, sha, main)):
            raise ValueError('Untrusted recovery control or source')
        current = api('actions/runs/' + str(event['run_id']))
        if (current['id'] != event['run_id'] or current['path'] != '.github/workflows/release-recovery.yml'
                or current['event'] != event['event'] or current['head_branch'] != control_ref.split('/',2)[2]
                or current['head_sha'] != control or current['run_attempt'] != event['attempt'] or current['status'] != 'in_progress'
                or current['repository']['id'] != tag_admission.REPOSITORY_ID
                or current['head_repository']['id'] != tag_admission.REPOSITORY_ID
                or current['actor']['id'] != event['actor_id']
                or current['actor']['login'] != event['actor'] or current['triggering_actor']['login'] != event['triggering_actor']):
            raise ValueError('Untrusted recovery run')
        version_release.run_actors(api, event, current)
        jobs = recovery_state.items(api, f"actions/runs/{event['run_id']}/attempts/{event['attempt']}/jobs", 'jobs')
        name = {'resume':'Resume same-batch publication', 'notify':'Notify recovered release',
                'notify-only':'Reconcile or retry release notification'}[role]
        current_jobs = [job for job in jobs if job['name'] == name]
        if len(current_jobs) != 1:
            raise ValueError('Missing or ambiguous recovery job')
        job = current_jobs[0]
        if (job['status'] != 'in_progress' or job['run_id'] != event['run_id'] or job['run_attempt'] != event['attempt']
                or job['head_sha'] != control or job['runner_name'] != event['runner_name']
                or type(job['runner_id']) is not int or job['runner_id'] < 1
                or job['runner_group_name'] != 'GitHub Actions' or 'ubuntu-24.04' not in job['labels']
                or event['runner_environment'] != 'github-hosted' or event['runner_os'] != 'Linux'
                or event['runner_arch'] != 'X64'):
            raise ValueError('Untrusted recovery runner')
        original = api(f"actions/runs/{event['source_run']}/attempts/{event['source_attempt']}")
        actor = original['actor']
        version_release.run_actors(api, {'actor':actor['login'], 'actor_id':actor['id'],
                                         'triggering_actor':original['triggering_actor']['login']}, original)
        if (original['id'] != event['source_run'] or original['run_attempt'] != event['source_attempt']
                or original['status'] != 'completed'):
            raise ValueError('Original run is not complete')
        identity = dict(repository_id=tag_admission.REPOSITORY_ID, event=original['event'],
                        actor=actor['login'], actor_id=actor['id'], triggering_actor=original['triggering_actor']['login'],
                        authorized=True, attempt=original['run_attempt'], run=original['id'], build=original['run_number'],
                        sha=sha, main_contains_sha=True, tag_sha=sha, ref=ref, version=ref.removeprefix('refs/tags/v'))
        if '-rc.' in original['head_branch']:
            if original['conclusion'] != 'success' or original['event'] != 'push':
                raise ValueError('Unsuccessful original candidate')
            identity['ref'] = 'refs/tags/' + original['head_branch']
            if candidate_refs.release_tag(identity) != ref[10:]:
                raise ValueError('Unexpected promotion scope')
            candidate_refs.check_origin(identity,api)
        elif push:
            raise ValueError('A formal push requires candidate evidence')
        recovery_state.tag_ref(identity, api)
        source_jobs = recovery_state.items(api, f"actions/runs/{identity['run']}/attempts/{identity['attempt']}/jobs", 'jobs')
        facts = round_evidence.validate(identity=identity, run=original, jobs=source_jobs, total_count=len(source_jobs))
        return identity, facts
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Incomplete recovery evidence') from error


def event_from_environment(environ):
    payload = json.loads(Path(environ['GITHUB_EVENT_PATH']).read_text(encoding='utf-8'))
    inputs = payload.get('inputs')
    if environ.get('GITHUB_EVENT_NAME') == 'push':
        from tools.release.github_read import GitHubRead
        ref = environ['GITHUB_REF']
        if (payload.get('created') is not True or payload.get('deleted') is not False
                or payload.get('forced') is not False or environ.get('GITHUB_REF_PROTECTED') != 'true'
                or not re.fullmatch('refs/tags/v'+tag_admission.SEMVER,ref)):
            raise ValueError('Invalid formal tag push')
        value = candidate_refs.promoted(GitHubRead(environ['GH_TOKEN']).api,ref[10:],environ['GITHUB_SHA'])
        inputs = dict(source_run=str(value.run),source_attempt=str(value.attempt),tag=ref[10:],reviewed_sha=value.sha)
    if (not isinstance(inputs, dict) or not {'source_run', 'source_attempt', 'reviewed_sha', 'tag'} <= set(inputs)
            or set(inputs) - {'source_run', 'source_attempt', 'reviewed_sha', 'tag', 'operation', 'publication_run', 'publication_attempt'}
            or not isinstance(inputs['source_run'], str) or not re.fullmatch('[1-9][0-9]*', inputs['source_run'])
            or not isinstance(inputs['source_attempt'], str) or not re.fullmatch('[1-9][0-9]*', inputs['source_attempt'])
            or not isinstance(inputs['reviewed_sha'], str) or not re.fullmatch(tag_admission.SHA, inputs['reviewed_sha'])
            or not isinstance(inputs['tag'], str) or not re.fullmatch('v' + tag_admission.SEMVER, inputs['tag'])):
        raise ValueError('Invalid recovery request')
    return dict(repository=environ['GITHUB_REPOSITORY'], repository_id=int(environ['GITHUB_REPOSITORY_ID']),
                event=environ['GITHUB_EVENT_NAME'], ref=environ['GITHUB_REF'],
                workflow_ref=environ['GITHUB_WORKFLOW_REF'], workflow_sha=environ['GITHUB_WORKFLOW_SHA'],
                control_sha=environ['GITHUB_SHA'], sha=inputs['reviewed_sha'], tag_ref='refs/tags/'+inputs['tag'],
                run_id=int(environ['GITHUB_RUN_ID']), source_run=int(inputs['source_run']),
                source_attempt=int(inputs['source_attempt']),
                attempt=int(environ['GITHUB_RUN_ATTEMPT']), actor=environ['GITHUB_ACTOR'],
                actor_id=int(environ['GITHUB_ACTOR_ID']), triggering_actor=environ['GITHUB_TRIGGERING_ACTOR'],
                runner_name=environ['RUNNER_NAME'], runner_environment=environ['RUNNER_ENVIRONMENT'],
                runner_os=environ['RUNNER_OS'], runner_arch=environ['RUNNER_ARCH'])


def main(environ, role='resume'):
    from tools.release.github_read import GitHubRead
    event = event_from_environment(environ)
    identity, _ = collect(event, api=GitHubRead(environ['GH_TOKEN']).api, role=role)
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as stream:
            for key in ('sha', 'run', 'attempt', 'build', 'ref', 'version'):
                print(key + '=' + str(identity[key]), file=stream)
    print('Authenticated original same-batch recovery source')


if __name__ == '__main__':
    import sys
    try:
        if len(sys.argv) > 2:
            raise ValueError('Unexpected recovery role')
        main(os.environ, sys.argv[1] if len(sys.argv) == 2 else 'resume')
    except Exception:
        sys.exit('Same-batch recovery admission failed')
