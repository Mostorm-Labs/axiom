"""Collect read-only inputs for the future tag admission policy.

Only a trusted workflow at the exact main revision may call this function.
It makes GET requests via the established release API and performs no writes.
This module is not connected to any production workflow.
"""
import re
import json
import os
from pathlib import Path

from tools.release import fixed_config, registry_preflight, tag_admission, version_pr


def collect(*, event, api=version_pr.api, registry_check=registry_preflight.check):
    try:
        context = dict(repository=event["repository"], repository_id=event["repository_id"],
                       event=event["event"], ref=event["ref"],
                       attempt=event["attempt"], sha=event["sha"], deleted=event["deleted"], forced=event["forced"])
        tag = context["ref"].removeprefix("refs/tags/")
        if not re.fullmatch("v" + tag_admission.SEMVER, tag):
            raise ValueError("Invalid version tag")
        if (context["event"] != "push" or context["repository"] != tag_admission.REPOSITORY
                or context["repository_id"] != tag_admission.REPOSITORY_ID
                or context["ref"] != "refs/tags/" + tag
                or context["attempt"] != 1 or context["deleted"] is not False or context["forced"] is not False
                or event["actor"] != "luckievan" or event["triggering_actor"] != event["actor"]
                or event["workflow_ref"] != tag_admission.REPOSITORY + "/.github/workflows/sdk-preview-release.yml@" + context["ref"]
                or event["workflow_sha"] != context["sha"]):
            raise ValueError("Untrusted release invocation")
        permission = api("collaborators/" + event["actor"] + "/permission")
        if permission["permission"] != "admin" or not version_pr.owner(permission["user"]):
            raise ValueError("Untrusted release actor")
        if (type(event["run_id"]) is not int or event["run_id"] < 1 or
                type(event["run_number"]) is not int or event["run_number"] < 1):
            raise ValueError("Missing release run identity")
        run = api("actions/runs/" + str(event["run_id"]))
        if (run["id"] != event["run_id"] or run["path"] != ".github/workflows/sdk-preview-release.yml"
                or run["event"] != "push" or run["head_sha"] != context["sha"] or run["run_attempt"] != 1
                or run["run_number"] != event["run_number"]
                or run["repository"]["id"] != tag_admission.REPOSITORY_ID
                or run["head_repository"]["id"] != tag_admission.REPOSITORY_ID
                or run["actor"]["login"] != event["actor"] or run["triggering_actor"]["login"] != event["actor"]):
            raise ValueError("Untrusted release run")
        # A failed, cancelled or completed prior tag run still consumes the
        # candidate: a new run must not race or silently republish its output.
        history = api("actions/workflows/sdk-preview-release.yml/runs?event=push&head_sha="
                      + context["sha"] + "&per_page=100")
        runs = history["workflow_runs"]
        if (not isinstance(runs, list) or type(history["total_count"]) is not int
                or history["total_count"] != len(runs) or len(runs) >= 100):
            raise ValueError("Incomplete release run history")
        matches = [entry for entry in runs if entry.get("head_branch") == tag]
        if (len(matches) != 1 or type(matches[0].get("id")) is not int
                or matches[0]["id"] != event["run_id"]):
            raise ValueError("Duplicate or missing tag release run")
        # Require a single annotated tag object bound to this event's revision.
        ref = api("git/ref/tags/" + tag)["object"]
        if ref["type"] != "tag" or not re.fullmatch(tag_admission.SHA, ref["sha"]):
            raise ValueError("Annotated tag required")
        tag_object = api("git/tags/" + ref["sha"])
        main = api("branches/main")["commit"]["sha"]
        if main != context["sha"]:
            raise ValueError("Tag is not the current main revision")
        pulls = api("commits/" + context["sha"] + "/pulls")
        if len(pulls) != 1:
            raise ValueError("Expected one associated version PR")
        pr = api("pulls/" + str(pulls[0]["number"]))
        head = pr["head"]["sha"]
        runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + head + "&per_page=100")
        if runs["total_count"] != len(runs["workflow_runs"]) or not runs["workflow_runs"]:
            raise ValueError("Incomplete PR validation history")
        run = max(runs["workflow_runs"], key=lambda item: item["run_number"])
        parts = run["display_title"].split()
        if (len(parts) != 7 or parts[:3] != ["verify", "#" + str(pr["number"]), "main"]
                or parts[3] != pr["base"]["sha"] or not re.fullmatch(tag_admission.SHA, parts[4])
                or not parts[5].isdigit() or parts[6] != "linux"):
            raise ValueError("Invalid PR validation identity")
        environments = {}
        for name in tag_admission.FIXED_ENVIRONMENTS:
            info = api("environments/" + name)
            policies = api("environments/" + name + "/deployment-branch-policies?per_page=100")
            tag_admission.protected_environment(info, policies, name)
            environments[name] = (info, policies)
        environment, policy = environments[tag_admission.ENVIRONMENT]
        releases = api("releases?per_page=100")
        if not isinstance(releases, list) or len(releases) >= 100:
            raise ValueError("Incomplete release listing")
        packages = registry_preflight.coordinates()
        statuses = registry_check(packages, "")
        result = tag_admission.admit(context=context, tag_object=tag_object, main_sha=main, version=tag[1:],
                                     tested=parts[4], checks=run["id"], environment=environment,
                                     policies=policy, releases=releases, package_status=statuses)
        if (api("branches/main")["commit"]["sha"] != main
                or api("git/ref/tags/" + tag)["object"] != ref):
            raise ValueError("Tag or main changed during admission")
        return result
    except (KeyError, TypeError, IndexError, AttributeError) as error:
        raise ValueError("Missing or malformed release snapshot") from error


def event_from_environment(environ):
    payload = json.loads(Path(environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))
    return dict(repository=environ["GITHUB_REPOSITORY"], repository_id=int(environ["GITHUB_REPOSITORY_ID"]),
                event=environ["GITHUB_EVENT_NAME"], ref=environ["GITHUB_REF"],
                attempt=int(environ["GITHUB_RUN_ATTEMPT"]),
                sha=environ["GITHUB_SHA"], deleted=payload["deleted"], forced=payload["forced"],
                actor=environ["GITHUB_ACTOR"], triggering_actor=environ["GITHUB_TRIGGERING_ACTOR"],
                run_id=int(environ["GITHUB_RUN_ID"]), run_number=int(environ["GITHUB_RUN_NUMBER"]),
                workflow_ref=environ["GITHUB_WORKFLOW_REF"],
                workflow_sha=environ["GITHUB_WORKFLOW_SHA"])


def write_proof(event, result, output):
    proof = dict(result, run=event["run_id"], attempt=event["attempt"],
                 ref=event["ref"], build=event["run_number"])
    with open(output, "a", encoding="utf-8") as stream:
        print("read_only_proof=" + json.dumps(proof, sort_keys=True, separators=(",", ":")), file=stream)


if __name__ == "__main__":
    event = event_from_environment(os.environ)
    result = collect(event=event)
    result.update(fixed_config.resolve(event, result, os.environ.get("AXIOM_RELEASE_RECIPIENT", "")))
    if os.environ.get("GITHUB_OUTPUT"):
        write_proof(event, result, os.environ["GITHUB_OUTPUT"])
    print("Read-only admission passed for", result["version"], result["sha"])
