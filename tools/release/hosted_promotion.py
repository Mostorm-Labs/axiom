"""Two automatic transitions on protected main. Never check out a PR or candidate here."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from tools.ci import changelist as notes, classify, impact, version_scope
from tools.release import (candidate_binding, candidate_refs, candidate_run, candidate_state, changelist,
                           github_read, promote, promotion_check, recovery_state, registry_preflight,
                           tag_admission, tag_authority, trusted_run, version_release)
from tools.release.candidate_run import require

REPO = tag_admission.REPOSITORY
RID = tag_admission.REPOSITORY_ID
WORKFLOW = '.github/workflows/' + promotion_check.WORKFLOW


def controller(e, api):
    """Bind the live job to this repository's original, protected default-branch run."""
    payload = json.loads(Path(e['GITHUB_EVENT_PATH']).read_text(encoding='utf-8'))
    control, event = e['GITHUB_SHA'], e['GITHUB_EVENT_NAME']
    number = int(e['GITHUB_RUN_ID'])
    require(e['GITHUB_REPOSITORY'] == REPO and e['GITHUB_REPOSITORY_ID'] == str(RID)
            and payload['repository']['id'] == RID and payload['repository']['default_branch'] == 'main'
            and e['GITHUB_REF'] == 'refs/heads/main' and e['GITHUB_REF_PROTECTED'] == 'true'
            and e['GITHUB_WORKFLOW_REF'] == REPO+'/'+WORKFLOW+'@refs/heads/main'
            and e['GITHUB_WORKFLOW_SHA'] == control and re.fullmatch(notes.SHA, control)
            and e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e['RUNNER_ARCH'] == 'X64' and e['GITHUB_RUN_ATTEMPT'] == '1'
            and number > 0 and event in ('push', 'workflow_run')
            and notes.git('rev-parse', 'HEAD').decode().strip() == control)
    promotion_check.current(api, control)
    live = api('actions/runs/'+str(number))
    user = live['actor']
    require(live['id'] == number and live['run_attempt'] == 1 and live['event'] == event
            and live['head_branch'] == 'main' and live['head_sha'] == control and live['path'] == WORKFLOW
            and live['repository']['id'] == live['head_repository']['id'] == RID
            and live['status'] == 'in_progress' and live['conclusion'] is None
            and user['login'] == live['triggering_actor']['login'] == e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR']
            and user['id'] == live['triggering_actor']['id'] == int(e['GITHUB_ACTOR_ID']))
    tag_authority.administrator(api, user)
    return payload, user


def first_candidate(repository, sha, api):
    """Both automatic transitions must derive the same first candidate from a real version PR."""
    merge, base, head = notes.git('rev-list', '--parents', '-1', sha).decode().split()
    require(merge == sha)
    version = json.loads(version_scope.blob(sha, version_scope.VERSION))['version']
    reviewed = notes.at(sha, version)
    real_base, pr = version_release.merged(sha, version, api, static=True)
    require(real_base == base and pr['state'] == 'closed' and pr['head']['sha'] == head)
    tag_authority.administrator(api, pr['merged_by'])
    ancestor = classify.find_merge_base(base, head)
    paths = classify.diff_paths(ancestor, head, pr['changed_files'])
    plan = dict(ancestor=ancestor, head=head, base=base, merge=sha, changed_count=pr['changed_files'],
                reasons=[dict(path=p) for p in paths], baseline=[])
    result = impact.version_pr_plan(plan, dict(repository=repository, pull_request=pr))
    require(result.get('version_pr') is True and result['selected'] == ['identity'] and not result['targets']
            and notes.path(version) in paths and not changelist.product_paths(reviewed.source, base, reviewed.scope))
    name = ('web-' if reviewed.scope == 'web' else '') + 'v' + version + '-rc.1'
    decision, _ = candidate_state.next_candidate(None, name, sha)
    return decision, pr


def merged_candidate(payload, control, user, api):
    require(payload['ref'] == 'refs/heads/main' and payload['after'] == control
            and payload['created'] is False and payload['deleted'] is False and payload['forced'] is False
            and payload['sender']['id'] == user['id'])
    decision, pr = first_candidate(payload['repository'], control, api)
    require(pr['base']['sha'] == payload['before'] and pr['merged_by']['id'] == user['id']
            and pr['merged_by']['login'] == user['login'])
    return decision


def successful_candidate(payload, control, user, api):
    source = payload['workflow_run']
    name, sha = source['head_branch'], source['head_sha']
    scope, version, ordinal = candidate_binding.parse_candidate(name)
    require(payload['action'] == 'completed' and source['event'] == 'push' and source['run_attempt'] == 1
            and source['head_repository']['id'] == RID and source['path'] == candidate_run.WORKFLOW
            and source['status'] == 'completed' and source['conclusion'] == 'success'
            and re.fullmatch(notes.SHA, sha) and trusted_run.ancestor(api, sha, control))
    original = candidate_run.original(api, name, sha)
    require(original['conclusion'] == 'success' and original['id'] == source['id']
            and original['run_number'] == source['run_number']
            and original['actor']['id'] == original['triggering_actor']['id'] == user['id'])
    # Existing tag-triggered publishers execute the original checkout. Admit
    # only sources with the protected control's exact delivery code and inputs.
    notes.git('diff', '--quiet', '--no-ext-diff', '--no-textconv', sha, control, '--',
              '.github', 'tools', 'deps.lock.json', 'semantic-sdk.lock.json', 'r1-full-skia-sdk.lock.json',
              *registry_preflight.SOURCE_FILES, notes.path(version))
    first = candidate_refs.public_name(name)+'-rc.1'
    origin, first_message = candidate_refs.annotated(api, first)
    expected, _ = first_candidate(payload['repository'], origin, api)
    require(expected.candidate == first and first_message == expected.encode()
            and trusted_run.ancestor(api, origin, sha))
    candidate_refs.check_slot(api, expected)
    if ordinal > 1:
        prior = candidate_refs.public_name(name)+'-rc.'+str(ordinal-1)
        prior_sha, message = candidate_refs.annotated(api, prior)
        previous = candidate_state.State(version, scope, prior, prior_sha, 'candidate')
        require(message == previous.encode() and trusted_run.ancestor(api, prior_sha, sha))
        candidate_refs.check_slot(api, previous)
        require(candidate_run.original(api, prior, prior_sha)['conclusion'] in ('cancelled','failure','timed_out'))
    return candidate_state.State(version, scope, name, sha, 'candidate')


def channels(api, e, state):
    """Reject missing environments before scheduling the credential-bearing job."""
    full = state.scope == 'full'
    environments = [tag_admission.TAG_ENVIRONMENT, 'axiom-release-preflight',
                    'axiom-release-publish', 'axiom-release-notify']
    workflows = ['sdk-preview-release.yml', promote.delivery_workflow(state.scope), promotion_check.WORKFLOW]
    if full:
        require(e['MOSAPI_ENABLED'] == 'true' and e['MOSAPI_PRODUCT_ID'] == '659'
                and re.fullmatch(r'age1[a-z0-9]{58}', e['AXIOM_RELEASE_RECIPIENT']))
        environments.extend(['axiom-release-verify', 'axiom-release-producer', 'axiom-release-mosapi'])
        workflows.append('sdk-mosapi.yml')
    for name in environments:
        path = 'environments/'+name
        policies = api(path+'/deployment-branch-policies?per_page=100')
        tag_admission.protected_environment(api(path), policies, name)
        if not full and name != tag_admission.TAG_ENVIRONMENT:
            require(any(p['type'] == 'tag' and p['name'] == 'web-v*' for p in policies['branch_policies']))
    for name in workflows:
        workflow = api('actions/workflows/'+name)
        require(workflow['path'] == '.github/workflows/'+name and workflow['state'] == 'active')


def vacant(api, state, *, initial):
    _, version, ordinal = candidate_binding.parse_candidate(state.candidate)
    if initial:
        require(ordinal == 1 and candidate_refs.inventory(api, version) == (set(), set()))
    else:
        require(candidate_refs.selected(api, state.candidate, state.sha) == state)
    prefix = 'axiom-slot-'+version+'-'
    slots = candidate_refs.names(api, prefix)
    require(len(slots) == (0 if initial else ordinal) and
            slots == {prefix+str(n+1) for n in range(len(slots))})


def authorize(e, api, download, *, verify):
    payload, user = controller(e, api)
    control, number = e['GITHUB_SHA'], int(e['GITHUB_RUN_ID'])
    initial = e['GITHUB_EVENT_NAME'] == 'push'
    state = (merged_candidate if initial else successful_candidate)(payload, control, user, api)
    vacant(api, state, initial=initial)
    channels(api, e, state)
    version = json.loads(version_scope.blob(state.sha, version_scope.VERSION))
    require(version['version'] == state.version and type(version['buildNumber']) is int and version['buildNumber'] == 0)
    reviewed = notes.at(state.sha, state.version, state.scope)
    notes.ancestor(reviewed.base, reviewed.source)
    notes.ancestor(reviewed.source, state.sha)
    if initial:
        return state, None
    args = (state.candidate, state.sha, control, number)
    if verify:
        value, message = promotion_check.receipt(api, download, *args, verify_packet=promote.verify_packet,
                                                 notes=reviewed.body)
        print('::notice::'+message)
    else:
        value = promotion_check.verify(api, download, user, *args, live=True, notes=reviewed.body)
    require((value.run, value.attempt, value.build) ==
            (payload['workflow_run']['id'], 1, payload['workflow_run']['run_number']))
    return state, value


def registry(e, api):
    """Read exact coordinates and the last publication without running package lifecycle scripts."""
    scope, version, _ = candidate_binding.parse_candidate(e['CANDIDATE'])
    sha = e['REVISION']
    packages = registry_preflight.coordinates_at(sha)
    if scope == 'web':
        packages = {registry_preflight.WEB: packages[registry_preflight.WEB]}
    else:
        require(set(packages) == {registry_preflight.WEB, registry_preflight.PROTOCOL})
    statuses = registry_preflight.check_auto(packages, namespaces='', newest=True)
    if scope == 'full':
        os.environ.pop('NODE_AUTH_TOKEN', None)
    candidate_refs.unoccupied(packages, statuses, recovery_state.items(api,'releases'), version, web=scope=='web')
    reviewed = notes.at(sha, version, scope)
    if scope == 'full':
        require((reviewed.baseline, reviewed.base) == changelist.baseline(scope))
        return
    os.environ.pop('GH_TOKEN', None)
    with tempfile.TemporaryDirectory() as tmp:
        config = Path(tmp)/'.npmrc'
        config.write_text('//npm.nearhub.cc/:_authToken=${NODE_AUTH_TOKEN}\n')
        os.environ['NPM_CONFIG_USERCONFIG'] = str(config)
        require((reviewed.baseline, reviewed.base) == changelist.baseline(scope))


def push_user(e, token):
    require(token and token != e['GH_TOKEN'])
    return json.loads(subprocess.check_output(['gh', 'api', 'user'], stderr=subprocess.PIPE,
        env=dict(PATH=e['PATH'], HOME=e['HOME'], GH_TOKEN=token)))


def create(e, api, download, token):
    """Reconstruct the decision on a clean main checkout before the only credentialed Git push."""
    state, value = authorize(e, api, download, verify=False)
    require((state.candidate, state.sha) == (e['CANDIDATE'], e['REVISION']))
    actor = tag_authority.authenticate(api, e['AXIOM_TAG_AUTHORITY'])
    user = push_user(e, token)
    require(user['id'] == actor)
    tag_authority.administrator(api, user)
    # Only an identity with push access can see occupied drafts.
    releases = recovery_state.items(github_read.GitHubRead(token).api, 'releases')
    require(not any(r['tag_name'] in ('v'+state.version, 'web-v'+state.version) for r in releases))
    name, message, decision = state.candidate, state.encode(), state
    if value is not None:
        name, message = candidate_refs.public_name(state.candidate), value.annotation()
        decision, _ = candidate_state.promote(state, value)
    vacant(api, state, initial=value is None)
    promotion_check.current(api, e['GITHUB_SHA'])
    promote.push_pair(promote.REMOTE, state.sha, name, message, decision, token=token)
    if value is None:
        require(candidate_refs.selected(api, name, state.sha) == state)
    else:
        require(candidate_refs.promoted(api, name, state.sha) == value)
    return promote.observe_push(api, decision, user)


def main():
    operation, = sys.argv[1:]
    token = os.environ.pop('AXIOM_TAG_PUSH_TOKEN', None)
    e = os.environ
    if operation == 'verify' and e['GITHUB_JOB'] == 'verify':
        state, _ = authorize(e, promote.api, promote.download, verify=True)
        with open(e['GITHUB_OUTPUT'], 'a', encoding='utf-8') as out:
            print('candidate='+state.candidate, 'revision='+state.sha, 'version='+state.version, sep='\n', file=out)
    elif operation == 'registry' and e['GITHUB_JOB'] == 'promote':
        registry(e, promote.api)
    elif operation == 'create' and e['GITHUB_JOB'] == 'promote':
        create(e, promote.api, promote.download, token)
    else:
        raise ValueError('Unexpected automatic release job')


if __name__ == '__main__':
    main()
