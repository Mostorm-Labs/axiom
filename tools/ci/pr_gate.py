"""Check the actual needs results, including selected jobs that never ran."""
import json
import os
import re
import sys

from tools.ci.classify import LANES

JOBS = {
    "windows_remote": ("windows_remote",),
    "cli": ("cli",), "headless": ("sdk", "headless"),
    "identity": ("identity",), "skia_tests": ("skia_tests",),
    "release": ("release",),
    "mac_host": ("mac_host",),
    "rn": ("rn",), "macos": ("macos",), "live": ("live",),
    "docs": ("docs",), "skill": ("skill",), "plugin": ("plugin",),
    "mcp": ("sdk", "mcp"), "protocol_package": ("protocol_package",),
    "core": ("core", "semantic"), "web": ("sdk",), "windows": ("win_sdk", "windows_adapter"),
    "android": ("android", "android_adapter"),
    "apple": ("apple", "apple_adapter"), "ci": ("ci",),
    "infrastructure": ("infrastructure", "release_contract"),
    "semantic_producer": ("semantic_producer",), "skia_producer": ("skia_producer",),
}


def headless_proof(needs, env):
    """Both producers may have succeeded on an earlier attempt of this run."""
    outputs = needs.get("headless", {}).get("outputs") or {}
    receipt = needs.get("sdk", {}).get("outputs", {}).get("web_receipt") or ""
    run, sha = env.get("GITHUB_RUN_ID", ""), env.get("GITHUB_SHA", "")
    if not re.fullmatch(r"[1-9][0-9]*", run) or not re.fullmatch(r"[0-9a-f]{40}", sha):
        return False
    if not re.fullmatch(r"[1-9][0-9]*", env.get("GITHUB_RUN_ATTEMPT", "")):
        return False
    prefix = f"{run}:{sha}:([1-9][0-9]*)"
    native = re.fullmatch(prefix, outputs.get("proof") or "")
    web = re.fullmatch(prefix + ":[0-9a-f]{64}", receipt)
    return bool(native and web and receipt == outputs.get("web")
                and int(web[1]) <= int(native[1]) <= int(env["GITHUB_RUN_ATTEMPT"])
                and re.fullmatch(r"[1-9][0-9]*", outputs.get("upload") or "")
                and all(outputs.get(step) == "success" for step in ("native", "install", "build", "tests")))


def check(selection, needs, env=os.environ):
    if not isinstance(selection, list) or not selection or len(set(selection)) != len(selection):
        return False
    if not set(selection) <= LANES or set(JOBS) != LANES:
        return False
    if needs.get("classify", {}).get("result") != "success":
        return False
    # A failed extra dependency signals a mismatch between routing and the DAG.
    if any(job.get("result") not in ("success", "skipped") for job in needs.values()):
        return False
    if "headless" in selection and not headless_proof(needs, env):
        return False
    return all(needs.get(job, {}).get("result") == "success"
               for lane in selection for job in JOBS[lane])


if __name__ == "__main__":
    try:
        selection = json.loads(os.environ["SELECTION"])
        needs = json.loads(os.environ["NEEDS"])
        ok = check(selection, needs)
    except (ValueError, TypeError, KeyError):
        ok = False
    print("PR gate:", "PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)
