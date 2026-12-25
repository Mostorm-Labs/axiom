"""Check the actual needs results, including selected jobs that never ran."""
import json
import os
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


def check(selection, needs):
    if not isinstance(selection, list) or not selection or len(set(selection)) != len(selection):
        return False
    if not set(selection) <= LANES or set(JOBS) != LANES:
        return False
    if needs.get("classify", {}).get("result") != "success":
        return False
    # A failed extra dependency signals a mismatch between routing and the DAG.
    if any(job.get("result") not in ("success", "skipped") for job in needs.values()):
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
