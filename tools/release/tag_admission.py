"""Read-only admission for a future protected tag release.

Callers must fetch complete, authenticated API snapshots. The existing version
PR evidence verifier is always invoked. This module never creates a release or tag.
It is not connected to the production workflow yet.
"""
import re
import os
import subprocess

from tools.release import registry_preflight, version_pr
from tools.ci import version_scope

REPOSITORY = "Mostorm-Labs/axiom"
REPOSITORY_ID = 1306396623
ENVIRONMENT = "axiom-release-publish"
FIXED_ENVIRONMENTS = ("axiom-release-preflight", "axiom-release-producer",
                      "axiom-release-verify", ENVIRONMENT)
SEMVER = r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)"
SHA = r"[0-9a-f]{40}"


def require(condition):
    if not condition:
        raise ValueError("Release admission rejected")


def protected_environment(info, policies, name=ENVIRONMENT):
    require(name in FIXED_ENVIRONMENTS and info["name"] == name and info["can_admins_bypass"] is False)
    require(info["deployment_branch_policy"] == {"protected_branches": False, "custom_branch_policies": True})
    require({r["type"] for r in info["protection_rules"]} == {"branch_policy"})
    entries = policies["branch_policies"]
    require(policies["total_count"] == len(entries) == 1)
    require(entries[0]["type"] == "tag" and entries[0]["name"] == "v*")


def immutable_tags(rulesets):
    """Require one active repository ruleset with no bypass for all version tags."""
    require(isinstance(rulesets, list))
    for rule in rulesets:
        if (rule.get("target") == "tag" and rule.get("enforcement") == "active"
                and rule.get("source_type") == "Repository" and rule.get("source") == REPOSITORY
                and rule.get("bypass_actors") == []
                and rule.get("conditions", {}).get("ref_name") == {"include": ["refs/tags/v*"], "exclude": []}
                and {item.get("type") for item in rule.get("rules", [])} >= {"update", "deletion"}):
            return
    raise ValueError("Missing immutable version tag protection")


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


def admit(*, context, tag_object, main_sha, version, tested, checks, environment,
          policies, rulesets, releases, package_status):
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
        require(type(checks) is int and checks > 0 and main_sha == sha)
        require(context["repository"] == REPOSITORY and context["repository_id"] == REPOSITORY_ID
                and context["event"] == "push" and context["ref"] == "refs/tags/" + tag
                and context["ref_protected"] is True and type(context["attempt"]) is int and context["attempt"] == 1
                and context["deleted"] is False and context["forced"] is False)
        require(tag_object["tag"] == tag and tag_object["object"]["type"] == "commit"
                and tag_object["object"]["sha"] == sha)
        immutable_tags(rulesets)
        protected_environment(environment, policies)
        require(isinstance(releases, list) and not any(r["draft"] or r["tag_name"] == tag for r in releases))
        coordinates = registry_preflight.coordinates()
        require(coordinates[registry_preflight.WEB] == version
                and coordinates[registry_preflight.PROTOCOL] == version)
        require(package_status == {name + "@" + value: "available" for name, value in coordinates.items()})
        base, pr = version_pr.evidence(sha, tested, checks, version)
        require(re.fullmatch(SHA, base) is not None and pr["merged"] is True
                and pr["merge_commit_sha"] == sha and pr["base"]["ref"] == "main")
        require(version_scope_verified(base, pr["head"]["sha"]))
        return {"version": version, "sha": sha, "tested": tested, "checks": checks}
    except (KeyError, TypeError, IndexError, AttributeError) as error:
        raise ValueError("Missing or malformed release admission evidence") from error
