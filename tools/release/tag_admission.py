"""Read-only admission for an authenticated tag release.

Callers must fetch complete, authenticated API snapshots. The existing version
PR evidence verifier is always invoked. This module never creates a release or tag.
The workflow supplies authenticated snapshots before any publication.
"""
import re
import os
import subprocess

from tools.release import registry_preflight, version_pr, version_release
from tools.ci import version_scope

REPOSITORY = "Mostorm-Labs/axiom"
REPOSITORY_ID = 1306396623
ENVIRONMENT = "axiom-release-publish"
FIXED_ENVIRONMENTS = ("axiom-release-preflight", "axiom-release-producer",
                      "axiom-release-verify", ENVIRONMENT, "axiom-release-notify")
OPTIONAL_ENVIRONMENTS = ("axiom-release-mosapi",)
TAG_ENVIRONMENT = "axiom-release-promote"
SEMVER = r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)"
SHA = r"[0-9a-f]{40}"


def require(condition):
    if not condition:
        raise ValueError("Release admission rejected")


def protected_environment(info, policies, name=ENVIRONMENT):
    main_only = OPTIONAL_ENVIRONMENTS + (TAG_ENVIRONMENT,)
    require(name in FIXED_ENVIRONMENTS + main_only and info["name"] == name and info["can_admins_bypass"] is False)
    require(info["deployment_branch_policy"] == {"protected_branches": False, "custom_branch_policies": True})
    require({r["type"] for r in info["protection_rules"]} == {"branch_policy"})
    entries = policies["branch_policies"]
    expected = {('branch', 'main')} if name in main_only else {('tag', 'v*')}
    if name in (ENVIRONMENT, 'axiom-release-notify'):
        expected.add(('branch', 'main'))
    if name in ('axiom-release-preflight', ENVIRONMENT, 'axiom-release-notify') and any(
            entry.get('name') == 'web-v*' for entry in entries):
        expected.add(('tag', 'web-v*'))
    require(policies["total_count"] == len(entries) == len(expected))
    require({(entry["type"], entry["name"]) for entry in entries} == expected)


def version_scope_verified(base, head):
    """Independently reject non-metadata changes in the reviewed version PR."""
    if not re.fullmatch(SHA, base) or not re.fullmatch(SHA, head):
        return False
    env = os.environ | {"GIT_NO_REPLACE_OBJECTS": "1"}
    raw = subprocess.check_output(["git", "diff", "--no-ext-diff", "--no-textconv", "--no-renames",
                                   "--name-only", "-z", base, head], env=env)
    if not raw or not raw.endswith(b"\0"):
        return False
    paths = [part.decode("utf-8") for part in raw[:-1].split(b"\0")]
    return len(paths) == len(set(paths)) and version_scope.synchronized(paths, base, head)


def admit(*, context, tag_object, main_sha, main_contains_sha, version, tested, checks, environment,
          policies, releases, package_status, evidence_fn=None):
    """Validate an exact tag, reviewed PR, environment, and unpublished coordinates.

    ``releases`` must be a complete list; ``package_status`` maps every package
    coordinate in the locked release plan to an authenticated registry result.
    The caller supplies the actual complete list and obtains statuses via
    registry_preflight.check. Unknown or first-creation status fails closed.
    """
    try:
        require(re.fullmatch(SEMVER, version) is not None)
        tag = "v" + version
        sha = context["sha"]
        require(re.fullmatch(SHA, sha) is not None and re.fullmatch(SHA, tested) is not None)
        require(type(checks) is int and checks > 0 and re.fullmatch(SHA, main_sha) is not None
                and main_contains_sha is True)
        require(context["repository"] == REPOSITORY and context["repository_id"] == REPOSITORY_ID
                and context["event"] in ("push", "workflow_dispatch") and context["ref"] == "refs/tags/" + tag
                and type(context["attempt"]) is int and context["attempt"] > 0
                and context["deleted"] is False and context["forced"] is False)
        require(tag_object["tag"] == tag and tag_object["object"]["type"] == "commit"
                and tag_object["object"]["sha"] == sha)
        protected_environment(environment, policies)
        require(isinstance(releases, list) and not any(r["tag_name"] == tag for r in releases))
        coordinates = registry_preflight.coordinates_at(sha)
        require(coordinates[registry_preflight.WEB] == version
                and coordinates[registry_preflight.PROTOCOL] == version)
        require(set(package_status) == {name + "@" + value for name, value in coordinates.items()}
                and all(package_status[name + "@" + value] == "available" or
                        (name in (registry_preflight.PROTOCOL, registry_preflight.MCP) and
                         package_status[name + "@" + value] == "empty initialized")
                        for name, value in coordinates.items()))
        base, pr = (evidence_fn or version_release.evidence)(sha, tested, checks, version)
        require(re.fullmatch(SHA, base) is not None and pr["merged"] is True
                and pr["merge_commit_sha"] == sha and pr["base"]["ref"] == "main")
        require(version_scope_verified(base, pr["head"]["sha"]))
        return {"version": version, "sha": sha, "tested": tested, "checks": checks}
    except (KeyError, TypeError, IndexError, AttributeError) as error:
        raise ValueError("Missing or malformed release admission evidence") from error
