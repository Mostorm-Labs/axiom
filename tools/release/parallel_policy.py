"""Parallel release DAG policy for authenticated same-attempt facts.

Facts must come from trusted current-attempt GitHub job results. Evaluation is
read-only and cannot start jobs, access signing identities, or publish anything.
"""
import re


HOSTS = {"web": "ubuntu-24.04", "protocol": "ubuntu-24.04",
         "windows_unsigned": "windows-ci-01", "apple_android": "mac-ci-arm64-03-Gin"}
BUILD = frozenset(HOSTS)
PUBLICATION = frozenset({"regression", "g0", "web", "protocol", "windows_unsigned", "windows_signed", "apple_android",
                         "package_verification", "web_cleanup", "windows_cleanup", "apple_cleanup",
                         "windows_signing_capacity"}) | {name + "_capacity" for name in BUILD}


def valid_identity(identity):
    try:
        sha = identity["sha"]
        ref = identity["ref"]
        return (identity["repository_id"] == 1306396623 and identity["event"] in ("push", "workflow_dispatch")
                and identity["authorized"] is True and isinstance(identity["actor"], str) and bool(identity["actor"])
                and type(identity["actor_id"]) is int and identity["actor_id"] > 0
                and isinstance(identity["triggering_actor"], str) and bool(identity["triggering_actor"])
                and type(identity["attempt"]) is int
                and identity["attempt"] > 0 and type(identity["run"]) is int and identity["run"] > 0
                and type(identity["build"]) is int and identity["build"] > 0
                and isinstance(sha, str) and bool(re.fullmatch("[0-9a-f]{40}", sha))
                and identity["main_contains_sha"] is True and identity["tag_sha"] == sha
                and isinstance(ref, str) and bool(re.fullmatch(r"refs/tags/v(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}", ref))
                and identity["version"] == ref.removeprefix("refs/tags/v"))
    except (KeyError, TypeError):
        return False


def ready(operation, identity, facts, *, runner=None):
    """Return whether a stage may start; cleanup remains available on failure."""
    if not valid_identity(identity) or not isinstance(facts, dict):
        return False

    def succeeded(name):
        item = facts.get(name)
        return (isinstance(item, dict) and item.get("result") == "success"
                and all(type(item.get(key)) is int for key in ("run", "attempt", "build"))
                and item.get("run") == identity["run"] and item.get("attempt") == identity["attempt"]
                and item.get("sha") == identity["sha"] and item.get("ref") == identity["ref"]
                and item.get("build") == identity["build"])

    if operation in {"web_cleanup", "windows_cleanup", "apple_cleanup"}:
        return succeeded("admission")
    if not succeeded("admission"):
        return False
    if operation == "regression":
        return True
    if operation in BUILD:
        return runner == HOSTS[operation] and succeeded(operation + "_capacity")
    if operation == "windows_sign":
        return (runner == HOSTS["windows_unsigned"] and succeeded("windows_unsigned")
                and succeeded("regression") and succeeded("windows_signing_capacity"))
    if operation == "package_verification":
        return all(succeeded(name) for name in ("regression", "web", "protocol", "windows_signed", "apple_android"))
    if operation == "publish":
        return all(succeeded(name) for name in PUBLICATION)
    return False
