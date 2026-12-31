"""Reconcile or retry a notification without republishing any product bytes."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from tools.release import candidate_refs
from tools.release import (batch_manifest, github_read, notification_guard, notification_status,
    package_inventory, pagination, publication_notice, recovery_admission, recovery_payload,
    recovery_state, registry_preflight, tag_admission, trusted_run, version_release, wecom_release)


def publication_source(*, event, identity, digest, release_id, api):
    run, attempt = event['publication_run'], event['publication_attempt']
    if run == identity['run'] and attempt == identity['attempt']:
        return None
    data = api(f'actions/runs/{run}/attempts/{attempt}')
    actor, trigger = data['actor'], data['triggering_actor']
    version_release.run_actors(api, {'actor':actor['login'], 'actor_id':actor['id'],
                                    'triggering_actor':trigger['login']}, data)
    main = api('branches/main')['commit']['sha']
    sha = data['head_sha']
    promoted = ('-rc.' in identity['ref'] and data['event']=='push'
                and data['head_branch']==candidate_refs.release_tag(identity) and sha==identity['sha'])
    if promoted:
        candidate_refs.check_origin(identity,api)
    # A failed notification also fails the formal delivery workflow. Only a
    # notification-only reconciliation can rely on its successful publish job.
    reconcile = promoted and event.get('operation') in ('notify','delivered','not-delivered')
    if (data['id'] != run or data['run_attempt'] != attempt or data['status'] != 'completed'
            or not (data['conclusion'] == 'success' or (reconcile and data['conclusion'] == 'failure'))
            or not (promoted or (data['event']=='workflow_dispatch' and data['head_branch']=='main'))
            or data['path'] != '.github/workflows/release-recovery.yml'
            or data['repository']['id'] != tag_admission.REPOSITORY_ID
            or data['head_repository']['id'] != tag_admission.REPOSITORY_ID
            or not re.fullmatch(tag_admission.SHA, sha) or not trusted_run.ancestor(api, sha, main)):
        raise ValueError('Untrusted recovery publisher')
    jobs = recovery_state.items(api, f'actions/runs/{run}/attempts/{attempt}/jobs', 'jobs')
    matches = [job for job in jobs if job['name'] == 'Resume same-batch publication']
    if len(matches) != 1:
        raise ValueError('Missing recovery publisher')
    if promoted:
        from tools.release import candidate_run
        candidate_run.job_success(jobs, 'Resume same-batch publication',
            ['Resume and read back the exact original batch', 'Remove recovery staging'], data)
    notes = pagination.collect(api, f"check-runs/{matches[0]['id']}/annotations?per_page=100", annotation=True)
    expected = f"Verified recovered batch {identity['run']}/{identity['attempt']}/{identity['sha']}/{digest}/{release_id}"
    if sum(note.get('message') == expected for note in notes) != 1:
        raise ValueError('Recovery publisher batch differs')
    return dict(run=run, attempt=attempt, sha=sha, job='Resume same-batch publication',
                step='Resume and read back the exact original batch')


def request(environ):
    event = recovery_admission.event_from_environment(environ)
    inputs = json.loads(Path(environ['GITHUB_EVENT_PATH']).read_text())['inputs']
    operation = inputs.get('operation')
    if operation not in ('notify', 'delivered', 'not-delivered'):
        raise ValueError('Invalid notification operation')
    for key in ('publication_run', 'publication_attempt'):
        if not isinstance(inputs.get(key), str) or not re.fullmatch('[1-9][0-9]*', inputs[key]):
            raise ValueError('Exact successful publication run and attempt required')
        event[key] = int(inputs[key])
    event['operation'] = operation
    return event


def main(environ):
    if environ.get('GITHUB_JOB') != 'notify-only' or environ.get('AXIOM_AUTO_NOTIFY') != 'true':
        raise ValueError('Untrusted notification recovery entry')
    event = request(environ)
    token = environ['GH_TOKEN']
    reader = github_read.GitHubRead(token)
    identity, facts = recovery_admission.collect(event, api=reader.api, role='notify-only')
    revision = subprocess.check_output(['git', '--no-replace-objects', 'rev-parse', 'HEAD'], text=True).strip()
    if revision != identity['sha']:
        raise ValueError('Notification source checkout differs')
    coordinates = registry_preflight.coordinates(Path.cwd())
    if any(coordinates.get(name) != identity['version'] for name in (registry_preflight.WEB, registry_preflight.PROTOCOL)):
        raise ValueError('Notification source version differs')
    payload, _ = recovery_payload.collect(identity=identity, facts=facts,
        include_mcp=registry_preflight.MCP in coordinates, api=reader.api, artifact_bytes=reader.artifact)
    files = payload['files']
    expected = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
    manifest = batch_manifest.contents(identity, {name:files[name] for name in expected}, expected)
    digest = hashlib.sha256(manifest).hexdigest()
    release = reader.api('releases/tags/' + candidate_refs.release_tag(identity))
    release_id = release['id']
    publisher = publication_source(event=event, identity=identity, digest=digest, release_id=release_id, api=reader.api)
    def published(candidate, item, manifest_digest):
        return publication_notice.verify(identity=candidate, facts=facts, files=files, release_id=item,
            manifest_digest=manifest_digest, api=reader.api, artifact_bytes=reader.artifact,
            asset_bytes=reader.asset, publisher=publisher)
    store = notification_status.NotificationStatus(token, identity['sha'], identity['run'])
    common = dict(identity=identity, facts=facts, manifest_digest=digest, release_id=release_id,
                  verify_published=published, claims=store.claims)
    if event['operation'] != 'notify':
        result = notification_guard.reconcile(**common, record=store.write, decision=event['operation'])
        print('Recorded verified notification observation: ' + result)
        return
    key = environ.get('WECOM_ROBOTS_KEY', '')
    if not re.fullmatch('[A-Za-z0-9_-]+', key):
        raise ValueError('Missing notification identity')
    secret = os.environ.pop('WECOM_ROBOTS_KEY', None)
    try:
        message_env = dict(environ, CHANNEL='full', GITHUB_SHA=identity['sha'],
                           GITHUB_REF_NAME=candidate_refs.release_tag(identity),
                           GITHUB_RUN_ID=str(identity['run']), GITHUB_RUN_NUMBER=str(identity['build']))
        message_env.pop('WECOM_ROBOTS_KEY', None)
        message = wecom_release.release_message(message_env)
    finally:
        if secret is not None: os.environ['WECOM_ROBOTS_KEY'] = secret
    if not message or len(message.encode('utf-8')) > wecom_release.MAX_MARKDOWN_BYTES:
        raise ValueError('Invalid notification content')
    result = notification_guard.send_once(**common, claim=lambda name:store.write(name, 'pending'),
        send=lambda:wecom_release.send_message(key, message), complete=lambda name:store.write(name, 'success'),
        reject=lambda name:store.write(name, 'failure'))
    if result == 'delivery-unknown':
        raise ValueError('Notification delivery is unknown; verify before reconciliation')
    print('Notification accepted or already recorded')


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('Notification recovery stopped; inspect original evidence, publication run and durable claim')
