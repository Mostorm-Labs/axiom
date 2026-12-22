"""Fail full conformance when jobs or decisions are missing or not passing."""
import json
import os
from pathlib import Path


def check(root, platform, repeats, source, folder):
    if root != "success" or platform != "success" or repeats < 1:
        return False
    try:
        for repeat in range(1, repeats + 1):
            decision = json.loads((folder / f"platform-release-decision-{repeat}.json").read_text())
            if decision["decision"] not in ("PASS", "PASS_WITH_OBSERVATIONS") or decision["identity"]["sourceCommit"] != source:
                return False
        if repeats > 1:
            comparison = json.loads((folder / "reproducibility-comparison.json").read_text())
            if comparison["status"] != "PASS":
                return False
    except (OSError, ValueError, KeyError, TypeError):
        return False
    return True


if __name__ == "__main__":
    if not check(os.environ["ROOT_RESULT"], os.environ["PLATFORM_RESULT"], int(os.environ["REPEATS"]), os.environ["SOURCE"], Path("out/g0-15")):
        raise SystemExit("full conformance failed or evidence missing")
