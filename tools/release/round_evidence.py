"""Derive same-run publication facts from authenticated GitHub job results.

This prospective verifier assumes the trusted control workflow enforces its
DAG and the manifest job uses an immutable unique artifact name. The caller
must separately authenticate source authorization, artifacts and the tag.
"""
from tools.release import candidate_refs
from tools.release import parallel_policy, producer_evidence

EXTRA = {
    'shadow-admission / admission': ('Verify read-only tag admission',),
    'sdk / regression-proof': ('Bind regression to this SDK candidate',),
    'sdk / release-conformance / hosted': ('Verify hosted route source and admission (shadow)', 'Run RELEASE conformance'),
    'sdk / protocol-candidate': ('Verify hosted source and admission (shadow)',
                                 'Build fixtures and test the packed protocol in a clean consumer',
                                 'Bind the Protocol packet to this verified job',
                                 'Check removal on this hosted producer even on cancellation'),
    'sdk / Check release delivery': ('Verify same-run handoff source (shadow)',
                                     'Require the actual SDK regression, platform evidence and sealed producer receipts',
                                     'Remove handoff admission control'),
    'sdk / verify-release': ('Verify same-run verifier source (shadow)',
                             'Verify release identity, SDK and demo pairs, shared fonts and native receipts',
                             'Record verified batch manifest', 'Retain immutable verified batch manifest',
                             'Check removal on this hosted producer even on cancellation'),
    'sdk / cleanup-delivery': ('Require receipts from the original hosts',),
}


def validate(*, identity, run, jobs, total_count):
    try:
        if not parallel_policy.valid_identity(identity):
            raise ValueError('Invalid release identity')
        if (run['id'] != identity['run'] or run['run_attempt'] != identity['attempt']
                or run['run_number'] != identity['build'] or run['head_sha'] != identity['sha']
                or run['head_branch'] != identity['ref'].removeprefix('refs/tags/')
                or run['event'] != identity['event'] or run['path'] != '.github/workflows/sdk-preview-release.yml'
                or run['status'] not in ('in_progress', 'completed')
                or run['repository']['id'] != 1306396623 or run['head_repository']['id'] != 1306396623
                or run['actor']['id'] != identity['actor_id'] or type(run['triggering_actor']['id']) is not int
                or run['triggering_actor']['id'] < 1 or run['actor']['login'] != identity['actor']
                or run['triggering_actor']['login'] != identity['triggering_actor']):
            raise ValueError('Untrusted original run')
        producer_evidence.validate(run_id=identity['run'], revision=identity['sha'], attempt=identity['attempt'],
                                   total_count=total_count, jobs=jobs)
        for name, required in EXTRA.items():
            matching = [job for job in jobs if job['name'] == name]
            if len(matching) != 1:
                raise ValueError('Missing or ambiguous release job')
            job = matching[0]
            if (job['run_id'] != identity['run'] or job['run_attempt'] != identity['attempt']
                    or job['head_sha'] != identity['sha'] or job['status'] != 'completed'
                    or job['conclusion'] != 'success' or type(job['runner_id']) is not int or job['runner_id'] < 1):
                raise ValueError('Untrusted release job')
            numbers = []
            for label in required:
                matches = [step for step in job['steps'] if step['name'] == label]
                if (len(matches) != 1 or matches[0]['status'] != 'completed'
                        or matches[0]['conclusion'] != 'success' or type(matches[0]['number']) is not int):
                    raise ValueError('Missing or unsuccessful release step')
                numbers.append(matches[0]['number'])
            if numbers != sorted(set(numbers)) or any(number < 1 for number in numbers):
                raise ValueError('Release steps are out of order')
        # These facts summarize only the authenticated workflow job results. The
        # caller must still check package bytes, signatures and live tag state.
        names = parallel_policy.PUBLICATION | {'admission'}
        return {name: dict(result='success', run=identity['run'], attempt=identity['attempt'],
                           sha=identity['sha'], ref=identity['ref'], build=identity['build']) for name in names}
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Malformed release job evidence') from error


def collect(event, *, api):
    """Authenticate a live tag run and derive facts from its complete job list."""
    import re
    from tools.release import recovery_state, retry_event, tag_admission, trusted_run, version_release
    try:
        sha, ref, control = event['sha'], event['ref'], event['control_sha']
        retry_event.validate(event['event'], sha, event.get('dispatch_inputs'))
        if (event['repository'] != tag_admission.REPOSITORY or event['repository_id'] != 1306396623
                or event['event'] not in ('push', 'workflow_dispatch') or event['deleted'] is not False or event['forced'] is not False
                or not isinstance(sha, str) or not re.fullmatch(tag_admission.SHA, sha)
                or not isinstance(control, str) or not re.fullmatch(tag_admission.SHA, control)
                or not isinstance(ref, str) or not candidate_refs.full_ref(ref)
                or event['workflow_sha'] != sha
                or event['workflow_ref'] != tag_admission.REPOSITORY + '/.github/workflows/sdk-preview-release.yml@' + ref
                or not (event['control_ref'] == tag_admission.REPOSITORY + '/.github/workflows/sdk-execute.yml@refs/heads/main'
                        or (control == sha and event['control_ref'] == event['workflow_ref']))
                or type(event['actor_id']) is not int
                or type(event['run_id']) is not int or type(event['attempt']) is not int
                or type(event['build']) is not int):
            raise ValueError('Untrusted release evidence context')
        main = api('branches/main')['commit']['sha']
        if not re.fullmatch(tag_admission.SHA, main) or not trusted_run.ancestor(api, sha, main) or not trusted_run.ancestor(api, control, main):
            raise ValueError('Source or control is outside main')
        tag = ref.removeprefix('refs/tags/')
        obj = api('git/ref/tags/' + tag)['object']
        if obj['type'] != 'tag' or not re.fullmatch(tag_admission.SHA, obj['sha']):
            raise ValueError('Annotated tag required')
        tag_object = api('git/tags/' + obj['sha'])
        if tag_object['tag'] != tag or tag_object['object']['type'] != 'commit' or tag_object['object']['sha'] != sha:
            raise ValueError('Release tag changed')
        identity = dict(repository_id=1306396623, event=event['event'], actor=event['actor'],
                        actor_id=event['actor_id'], triggering_actor=event['triggering_actor'], authorized=True,
                        attempt=event['attempt'], run=event['run_id'], build=event['build'], sha=sha,
                        main_contains_sha=True, tag_sha=sha, ref=ref, version=candidate_refs.version_of(ref))
        run = api('actions/runs/' + str(identity['run']))
        version_release.run_actors(api, event, run)
        jobs = recovery_state.items(api, f"actions/runs/{identity['run']}/attempts/{identity['attempt']}/jobs", 'jobs')
        return identity, validate(identity=identity, run=run, jobs=jobs, total_count=len(jobs))
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Missing release evidence') from error


def main(environ):
    import json
    from tools.release import trusted_run
    from tools.release.github_read import GitHubRead
    event = trusted_run.event_from_environment(environ)
    reader = GitHubRead(environ['GH_TOKEN'])
    identity, facts = collect(event, api=reader.api)
    if environ.get('GITHUB_OUTPUT'):
        proof = {'identity': identity, 'facts': facts}
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as stream:
            print('round_evidence=' + json.dumps(proof, sort_keys=True, separators=(',', ':')), file=stream)
    print('Verified same-run release job evidence')


if __name__ == '__main__':
    import os
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('Cannot verify same-run release evidence')
