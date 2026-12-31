"""Collect read-only inputs for tag admission.

Only a trusted workflow at the exact main revision may call this function.
It makes GET requests via the established release API and performs no writes.
The tag workflow calls this module before publication.
"""
import re
import json
import os
from pathlib import Path

from tools.release import candidate_refs, fixed_config, pagination, registry_preflight, retry_event, tag_admission, version_pr



def require_ancestor(api, sha, main):
    if not isinstance(main, str) or not re.fullmatch(tag_admission.SHA, main):
        raise ValueError("Invalid main identity")
    if sha != main:
        comparison = api("compare/" + sha + "..." + main + "?per_page=1")
        if (comparison["status"] != "ahead" or comparison["base_commit"]["sha"] != sha
                or comparison["merge_base_commit"]["sha"] != sha):
            raise ValueError("Release or control is not an ancestor of main")


def collect(*, event, api=version_pr.api, registry_check=registry_preflight.check_auto):
    try:
        context = dict(repository=event["repository"], repository_id=event["repository_id"],
                       event=event["event"], ref=event["ref"],
                       attempt=event["attempt"], sha=event["sha"], deleted=event["deleted"], forced=event["forced"])
        retry_event.validate(context['event'], context['sha'], event.get('dispatch_inputs'))
        tag = context["ref"].removeprefix("refs/tags/")
        candidate = '-rc.' in tag
        if candidate:
            version = candidate_refs.version_of(context['ref'])
            if context['event'] != 'push' or context['attempt'] != 1:
                raise ValueError('Use a new candidate for a fresh Build')
        elif not re.fullmatch("v" + tag_admission.SEMVER, tag):
            raise ValueError("Invalid version tag")
        if (context["event"] not in ("push", "workflow_dispatch") or context["repository"] != tag_admission.REPOSITORY
                or context["repository_id"] != tag_admission.REPOSITORY_ID
                or context["ref"] != "refs/tags/" + tag
                or not isinstance(context["sha"], str) or not re.fullmatch(tag_admission.SHA, context["sha"])
                or type(context["attempt"]) is not int or context["attempt"] < 1
                or context["deleted"] is not False or context["forced"] is not False
                or not isinstance(event["actor"], str) or not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?", event["actor"])
                or type(event["actor_id"]) is not int or event["actor_id"] < 1
                or event["workflow_ref"] != tag_admission.REPOSITORY + "/.github/workflows/sdk-preview-release.yml@" + context["ref"]
                or event["workflow_sha"] != context["sha"]
                or not isinstance(event["control_sha"], str) or not re.fullmatch(tag_admission.SHA, event["control_sha"])
                or event["control_ref"] != tag_admission.REPOSITORY + '/.github/workflows/tag-admission-shadow.yml@refs/heads/main'):
            raise ValueError("Untrusted release invocation")
        from tools.release import version_release
        if (type(event["run_id"]) is not int or event["run_id"] < 1 or
                type(event["run_number"]) is not int or event["run_number"] < 1):
            raise ValueError("Missing release run identity")
        run = api("actions/runs/" + str(event["run_id"]))
        if (run["id"] != event["run_id"] or run["path"] != ".github/workflows/sdk-preview-release.yml"
                or run["event"] != context["event"] or run["head_sha"] != context["sha"] or run["run_attempt"] != context["attempt"]
                or run["run_number"] != event["run_number"]
                or run["repository"]["id"] != tag_admission.REPOSITORY_ID
                or run["head_repository"]["id"] != tag_admission.REPOSITORY_ID
                or run["actor"]["login"] != event["actor"] or run["triggering_actor"]["login"] != event["triggering_actor"]
                or run["actor"]["id"] != event["actor_id"]):
            raise ValueError("Untrusted release run")
        version_release.run_actors(api, event, run)
        # Old completed attempts do not forbid a fresh Build. Another live run
        # for the same tag would race external publication, so reject it.
        runs = pagination.collect(api, "actions/workflows/sdk-preview-release.yml/runs?head_sha="
                                  + context["sha"] + "&per_page=100", "workflow_runs")
        matches = [entry for entry in runs if entry.get("head_branch") == tag]
        if (sum(type(entry.get("id")) is int and entry["id"] == event["run_id"] for entry in matches) != 1
                or any(type(entry.get("id")) is not int or entry.get("status") not in
                       ("queued", "in_progress", "waiting", "pending", "requested", "completed") for entry in matches)
                or any(entry["id"] != event["run_id"] and entry["status"] != "completed" for entry in matches)):
            raise ValueError("Concurrent or missing tag release run")
        # Require a single annotated tag object bound to this event's revision.
        ref = api("git/ref/tags/" + tag)["object"]
        if ref["type"] != "tag" or not re.fullmatch(tag_admission.SHA, ref["sha"]):
            raise ValueError("Annotated tag required")
        tag_object = api("git/tags/" + ref["sha"])
        main = api("branches/main")["commit"]["sha"]
        for source in {context["sha"], event["control_sha"]}:
            require_ancestor(api, source, main)
        if candidate:
            if (run['head_branch'] != tag or run['status'] not in ('in_progress', 'queued')
                    or len(matches) != 1):
                raise ValueError('Candidate run or target mismatch')
            candidate_refs.selected(api, tag, context['sha'])
        else:
            pulls = pagination.collect(api, "commits/" + context["sha"] + "/pulls?per_page=100")
            if len(pulls) != 1:
                raise ValueError("Expected one associated version PR")
            pr = api("pulls/" + str(pulls[0]["number"]))
            head = pr["head"]["sha"]
            runs = pagination.collect(api, "actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha="
                                      + head + "&per_page=100", "workflow_runs")
            run = version_release.latest_verification({"workflow_runs": runs, "total_count": len(runs)},
                                                      pr["number"], pr["base"]["sha"])
            parts = run["display_title"].split()
            if (len(parts) != 7 or parts[:3] != ["verify", "#" + str(pr["number"]), "main"]
                    or parts[3] != pr["base"]["sha"] or not re.fullmatch(tag_admission.SHA, parts[4])
                    or not parts[5].isdigit() or parts[6] != "linux"):
                raise ValueError("Invalid PR validation identity")
        environments = {}
        names = tag_admission.FIXED_ENVIRONMENTS + (tag_admission.OPTIONAL_ENVIRONMENTS if event.get('mosapi_enabled') is True else ())
        for name in names:
            info = api("environments/" + name)
            policies = api("environments/" + name + "/deployment-branch-policies?per_page=100")
            tag_admission.protected_environment(info, policies, name)
            environments[name] = (info, policies)
        environment, policy = environments[tag_admission.ENVIRONMENT]
        releases = pagination.collect(api, "releases?per_page=100")
        packages = registry_preflight.coordinates_at(context['sha'])
        configured = os.environ.get('AXIOM_EMPTY_NAMESPACES', '')
        for name in ('axiom-release-preflight', 'axiom-release-publish'):
            registry_preflight.verify_namespaces(api, name, configured)
        statuses = registry_check(packages, "")
        if candidate:
            candidate_refs.unoccupied(packages, statuses, releases, version)
            result = dict(version=version, sha=context['sha'], tested=context['sha'], checks=event['run_id'])
        else:
            result = tag_admission.admit(context=context, tag_object=tag_object, main_sha=main, main_contains_sha=True, version=tag[1:],
                                         tested=parts[4], checks=run["id"], environment=environment,
                                         policies=policy, releases=releases, package_status=statuses,
                                         evidence_fn=lambda sha, tested, checks, version: version_release.evidence(
                                             sha, tested, checks, version, api=api))
        current_main = api("branches/main")["commit"]["sha"]
        for source in {context["sha"], event["control_sha"]}:
            require_ancestor(api, source, current_main)
        if api("git/ref/tags/" + tag)["object"] != ref:
            raise ValueError("Tag changed during admission")
        return result
    except (KeyError, TypeError, IndexError, AttributeError) as error:
        raise ValueError("Missing or malformed release snapshot") from error


def event_from_environment(environ):
    payload = json.loads(Path(environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))
    if environ["GITHUB_EVENT_NAME"] == "push" and ("deleted" not in payload or "forced" not in payload):
        raise ValueError("Incomplete push event")
    retry_event.validate(environ['GITHUB_EVENT_NAME'], environ['GITHUB_SHA'], payload.get('inputs'))
    event = dict(repository=environ["GITHUB_REPOSITORY"], repository_id=int(environ["GITHUB_REPOSITORY_ID"]),
                event=environ["GITHUB_EVENT_NAME"], ref=environ["GITHUB_REF"],
                attempt=int(environ["GITHUB_RUN_ATTEMPT"]),
                sha=environ["GITHUB_SHA"], deleted=payload.get("deleted", False), forced=payload.get("forced", False),
                actor=environ["GITHUB_ACTOR"], actor_id=int(environ["GITHUB_ACTOR_ID"]),
                triggering_actor=environ["GITHUB_TRIGGERING_ACTOR"],
                run_id=int(environ["GITHUB_RUN_ID"]), run_number=int(environ["GITHUB_RUN_NUMBER"]),
                workflow_ref=environ["GITHUB_WORKFLOW_REF"],
                workflow_sha=environ["GITHUB_WORKFLOW_SHA"], control_sha=environ["CONTROL_SHA"],
                control_ref=environ["CONTROL_REF"])
    if environ.get("MOSAPI_ENABLED", "").lower() == "true":
        event["mosapi_enabled"] = True
    if environ['GITHUB_EVENT_NAME'] == 'workflow_dispatch':
        event['dispatch_inputs'] = payload['inputs']
    return event


def write_proof(event, result, output):
    proof = dict(result, run=event["run_id"], attempt=event["attempt"],
                 ref=event["ref"], build=event["run_number"])
    with open(output, "a", encoding="utf-8") as stream:
        print("read_only_proof=" + json.dumps(proof, sort_keys=True, separators=(",", ":")), file=stream)


if __name__ == "__main__":
    event = event_from_environment(os.environ)
    result = collect(event=event)
    fixed_config.retention(os.environ.get('AXIOM_RELEASE_RETENTION_DAYS', ''), os.environ['GITHUB_RETENTION_DAYS'])
    result.update(fixed_config.resolve(event, result, os.environ.get("AXIOM_RELEASE_RECIPIENT", "")))
    if os.environ.get("GITHUB_OUTPUT"):
        write_proof(event, result, os.environ["GITHUB_OUTPUT"])
    print("Read-only admission passed for", result["version"], result["sha"])
