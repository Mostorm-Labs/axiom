"""Require the newest main push regression for the exact release revision."""
import json
import os
import sys


def check(runs, sha):
    if not isinstance(runs, list) or not sha:
        return False
    matches = [r for r in runs if r.get("headSha") == sha and r.get("headBranch") == "main" and r.get("event") == "push"]
    if not matches:
        return False
    latest = max(matches, key=lambda r: r.get("databaseId", 0))
    return latest.get("status") == "completed" and latest.get("conclusion") == "success"


if __name__ == "__main__":
    try:
        ok = check(json.load(sys.stdin), os.environ["GITHUB_SHA"])
    except (ValueError, TypeError, KeyError):
        ok = False
    if not ok:
        raise SystemExit("No successful latest main regression for this exact revision")
