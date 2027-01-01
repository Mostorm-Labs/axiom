"""Notify a successfully read-back formal Web publication, at most once."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from tools.ci import changelist
from tools.release import (github_read, notification_guard, notification_status, recovery_state,
                           tag_admission, trusted_run, version_release, web_formal, wecom_release)

PUBLISH_JOB = 'formal-web / web'
PUBLISH_STEP = 'Publish one verified Web tarball and read back installed bytes'
NOTICE_JOB = 'formal-web / Notify verified Web release'


def require(ok):
    if not ok:
        raise ValueError('Unverified Web notification')


def publication(run_id, api, *, recovery, package_digest=None):
    require(isinstance(run_id, str) and re.fullmatch('[1-9][0-9]*', run_id))
    run = api('actions/runs/' + run_id)
    if run.get('path') == '.github/workflows/web-delivery.yml':
        # The formal workflow has a different counter. Even after artifact expiry,
        # authenticate the original successful readback and the protected binding.
        from tools.release import candidate_refs, candidate_run
        sha, tag, attempt = run['head_sha'], run['head_branch'], run['run_attempt']
        require(run['id'] == int(run_id) and run['event'] == 'push'
                and type(attempt) is int and attempt > 0 and re.fullmatch('web-v'+web_formal.SEMVER, tag)
                and re.fullmatch('[0-9a-f]{40}', sha)
                and run['repository']['id'] == run['head_repository']['id'] == tag_admission.REPOSITORY_ID
                and (run['status'] == 'completed' if recovery else run['status'] in ('in_progress', 'queued')))
        version_release.run_actors(api, dict(actor=run['actor']['login'], actor_id=run['actor']['id'],
                                            triggering_actor=run['triggering_actor']['login']), run)
        main = api('branches/main')
        require(main['protected'] is True and trusted_run.ancestor(api, sha, main['commit']['sha']))
        winner = candidate_refs.promoted(api, tag, sha)
        original = api(f'actions/runs/{winner.run}/attempts/{winner.attempt}')
        require(original['id'] == winner.run and original['run_attempt'] == winner.attempt == 1
                and original['event'] == 'push' and original['path'] == candidate_run.WORKFLOW
                and original['head_branch'] == winner.candidate and original['head_sha'] == sha
                and original['repository']['id'] == original['head_repository']['id'] == tag_admission.REPOSITORY_ID
                and original['status'] == 'completed' and original['conclusion'] == 'success'
                and original['run_number'] == winner.build)
        jobs = recovery_state.items(api, f'actions/runs/{run_id}/attempts/{attempt}/jobs', 'jobs')
        candidate_run.job_success(jobs, 'Publish Web candidate',
            ['Publish and read back original Web package', 'Remove Web delivery staging'], run)
        identity = dict(run=winner.run, sha=sha, build=winner.build, version=winner.version)
        # Unlike full delivery, notification-only Web recovery remains usable
        # after Actions artifacts expire. Authenticate the original Git blob
        # and the tarball receipt against the immutable promotion digest.
        notes = changelist.at(sha, winner.version, 'web', historical=True)
        if notes:
            from tools.release import candidate_npm
            # Only recovery has checks:read. The normal notifier already
            # verified the tarball digest in candidate_run.inspect().
            if recovery:
                jobs = recovery_state.items(api, f'actions/runs/{winner.run}/attempts/1/jobs', 'jobs')
                producer, _ = candidate_run.web_job(jobs, original, full=False)
                package_digest = candidate_run.web_digest(api, producer)
            require(isinstance(package_digest, str) and re.fullmatch('[0-9a-f]{64}', package_digest))
            data = candidate_npm.web_manifest(winner.candidate, sha, winner.run, winner.build, package_digest, notes.body)
            require(hashlib.sha256(data).hexdigest() == winner.manifest_sha256)
            identity['changelist'] = notes.body
        return identity
    sha, build = run['head_sha'], run['run_number']
    require(run['id'] == int(run_id) and run['run_attempt'] == 1
            and run['path'] == web_formal.WORKFLOW and run['event'] == 'workflow_dispatch'
            and run['head_branch'] == 'main' and re.fullmatch('[0-9a-f]{40}', sha)
            and type(build) is int and 0 < build <= web_formal.MAX_BUILD
            and run['repository']['id'] == run['head_repository']['id'] == tag_admission.REPOSITORY_ID
            and run['actor']['login'] == run['triggering_actor']['login'] == 'luckievan'
            and run['actor']['id'] == run['triggering_actor']['id'])
    if recovery:
        require(run['status'] == 'completed' and run['conclusion'] in ('success', 'failure'))
    else:
        require(run['status'] == 'in_progress')
    version_release.maintainer(api, dict(login='luckievan', id=run['actor']['id'], type='User'))
    main = api('branches/main')['commit']['sha']
    require(re.fullmatch('[0-9a-f]{40}', main) and trusted_run.ancestor(api, sha, main))
    jobs = recovery_state.items(api, f'actions/runs/{run_id}/attempts/1/jobs', 'jobs')
    publishers = [j for j in jobs if j['name'] == PUBLISH_JOB]
    notices = [j for j in jobs if j['name'] == NOTICE_JOB]
    require(len(publishers) == len(notices) == 1)
    job = publishers[0]
    steps = [s for s in job['steps'] if s['name'] == PUBLISH_STEP]
    require(job['run_id'] == int(run_id) and job['run_attempt'] == 1 and job['head_sha'] == sha
            and job['status'] == 'completed' and job['conclusion'] == 'success'
            and type(job['runner_id']) is int and job['runner_id'] > 0 and len(steps) == 1
            and steps[0]['status'] == 'completed' and steps[0]['conclusion'] == 'success')
    notice = notices[0]
    require(notice['run_id'] == int(run_id) and notice['run_attempt'] == 1 and notice['head_sha'] == sha)
    # The marker excludes old Web releases which had no automatic notice path.
    data = json.loads(subprocess.check_output(['git', '--no-replace-objects', 'show', sha + ':sdk/version.json']))
    version = data['version']
    require(isinstance(version, str) and re.fullmatch(web_formal.SEMVER, version) and data['buildNumber'] == 0)
    return dict(run=int(run_id), sha=sha, build=build, version=version)


def claim_context(identity):
    batch = {key:identity[key] for key in ('sha', 'version', 'build', 'run')}
    digest = hashlib.sha256(json.dumps(batch, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    return 'axiom-release-notification/' + digest


def message(identity):
    return wecom_release.formal_message(identity, 'web')


def deliver(identity, store, operation, send):
    name = claim_context(identity)
    history = store.claims(name)
    state = notification_guard.state(history)
    if operation in ('delivered', 'not-delivered'):
        require(state == 'unknown')
        outcome = 'success' if operation == 'delivered' else 'failure'
        store.write(name, outcome)
        require(store.claims(name) == history + [outcome])
        return operation
    require(operation == 'notify')
    if state == 'sent':
        return 'already-sent'
    if state == 'unknown':
        raise ValueError('Delivery unknown; reconcile before retry')
    store.write(name, 'pending')
    require(store.claims(name) == history + ['pending'])
    try:
        send()
    except wecom_release.WeComRejected:
        store.write(name, 'failure')
        require(store.claims(name) == history + ['pending', 'failure'])
        raise
    store.write(name, 'success')
    require(store.claims(name) == history + ['pending', 'success'])
    return 'sent'


def main(e):
    key = e.get('WECOM_ROBOTS_KEY', '')
    # Do not pass the webhook key to Git or other child processes.
    os.environ.pop('WECOM_ROBOTS_KEY', None)
    payload = json.loads(Path(e['GITHUB_EVENT_PATH']).read_text())
    recovery = e['GITHUB_JOB'] == 'notify-only'
    require(e['GITHUB_REPOSITORY'] == web_formal.REPO and e['GITHUB_REPOSITORY_ID'] == '1306396623'
            and e['GITHUB_EVENT_NAME'] == 'workflow_dispatch' and e['GITHUB_REF'] == 'refs/heads/main'
            and e['GITHUB_REF_PROTECTED'] == 'true' and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR'] == 'luckievan'
            and e['GITHUB_SHA'] == e['GITHUB_WORKFLOW_SHA'] == e['CONTROL_SHA']
            and e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e['RUNNER_ARCH'] == 'X64')
    if recovery:
        require(e['GITHUB_WORKFLOW_REF'] == web_formal.REPO + '/.github/workflows/web-notification-recovery.yml@refs/heads/main'
                and e['CONTROL_REF'] == e['GITHUB_WORKFLOW_REF'] and e['GITHUB_RUN_ATTEMPT'] == '1')
        run_id, operation = payload['inputs']['source_run'], payload['inputs']['operation']
    else:
        web_formal.context(e, payload)
        run_id, operation = e['GITHUB_RUN_ID'], 'notify'
    reader = github_read.GitHubRead(e['GH_TOKEN'])
    info = reader.api('environments/axiom-release-notify')
    policies = reader.api('environments/axiom-release-notify/deployment-branch-policies?per_page=100')
    tag_admission.protected_environment(info, policies, 'axiom-release-notify')
    identity = publication(run_id, reader.api, recovery=recovery)
    if not recovery:
        require(identity['sha'] == e['GITHUB_SHA'] and identity['build'] == int(e['GITHUB_RUN_NUMBER']))
    content = message(identity)
    require(len(content.encode('utf-8')) <= wecom_release.MAX_MARKDOWN_BYTES)
    if operation == 'notify':
        require(re.fullmatch('[A-Za-z0-9_-]+', key))
    store = notification_status.NotificationStatus(e['GH_TOKEN'], identity['sha'], identity['run'])
    result = deliver(identity, store, operation, lambda: wecom_release.send_message(key, content))
    print('Web notification state:', result)


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('Web notification stopped; inspect the original publication and durable claim')
