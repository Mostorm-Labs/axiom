"""Check the actual needs results, including selected jobs that never ran."""
import json
import os
import re
import sys

from tools.ci import apple_targets, targets
from tools.ci.classify import LANES, mac_mode
from tools.ci.pr_mac import validate

JOBS = {
    "rnw": ("rnw",), "web_server": ("sdk", "web_server"),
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


def mac_proof(selection, needs, env):
    mode = mac_mode(selection)
    plan = needs["classify"].get("outputs", {})
    if mode != "none" and (plan.get("mac") != mode or plan.get("reviewed") not in ("true", "false")):
        return False
    active = {job for job in ("headless", "mac_bundle") if needs.get(job, {}).get("result") == "success"}
    if mode == "none":
        return not active
    if plan["reviewed"] == "true":
        return mode == "single" and not active
    job = "headless" if mode == "headless" else "mac_bundle"
    if active != {job}:
        return False
    try:
        outputs = needs[job]["outputs"]
        web = needs["sdk"]["outputs"]["web_receipt"] if job == "headless" else ""
        if job == "headless" and outputs["web_identity"] != needs["sdk"]["outputs"]["web_identity"]:
            return False
        proof = json.loads(outputs["evidence"])
        dispatch = json.loads(plan["plan"])
        if "child" in proof:
            roles = json.loads(plan["apple_targets"])
            if "mac_host" in selection:
                roles.append("mac_host")
            tasks = targets.subset("mac", json.loads(plan["targets"]))
            roles.extend(tasks)
            if (plan.get("local_bundle") != "true" or mode not in ("hosted", "single", "headless")
                    or not set(tasks) <= targets.LOCAL_MAC | (targets.mac_consumers.ALL if web else set())
                    or (job == "headless" and (not web or proof["web"] != web or proof["web_identity"] != outputs["web_identity"]
                                              or not re.fullmatch(r"[1-9][0-9]*:sha256:[a-f0-9]{64}:[a-f0-9]{64}", proof.get("browser_in", ""))
                                              or not re.fullmatch(r"[a-f0-9]{64}", proof.get("browser_out_sha256", ""))
                                              or outputs.get("browser_proof") != ":".join((
                                                  str(proof["parent"]), str(proof["child"]), proof["merge"], proof["tree"],
                                                  web.rsplit(":", 1)[1], proof["browser_in"].rsplit(":", 1)[1],
                                                  proof["browser_out_sha256"], "linux-chrome"))
                                              or not targets.mac_consumers.validate(tasks, selection)))
                    or proof["roles"] != sorted(roles) or not roles or len(roles) != len(set(roles))
                    or proof["runner"] not in (490, 666) or proof["attempt"] != 1
                    or env["GITHUB_RUN_ATTEMPT"] != "1" or dispatch["attempt"] != 1
                    or proof["parent"] != int(env["GITHUB_RUN_ID"]) or proof["parent"] == proof["child"]
                    or proof["job"] == proof["proxy"] or proof["merge"] != env["GITHUB_SHA"]
                    or any(type(proof[k]) is not int or proof[k] < 1 for k in ("child","job","proxy","artifact"))
                    or proof["tree"] != dispatch["tree"]
                    or not re.fullmatch("sha256:[a-f0-9]{64}", proof["outer"])
                    or not re.fullmatch("[a-f0-9]{64}", proof["inner"])):
                return False
            with open(env["GITHUB_EVENT_PATH"]) as event:
                pr = json.load(event)["pull_request"]
            if any(proof[k] != pr[k]["sha"] for k in ("base", "head")):
                return False
            mapping = {"device":"ios-arm64", "simulator":"ios-simulator-arm64", "native":"macos-arm64",
                       "adapter":"adapter", "darwin":"mac_host"}
            return all(outputs.get(k) == ("success" if v in roles else "skipped") for k,v in mapping.items())
        validate(proof, selection, plan["simulator"], web, env,
                 json.loads(plan["apple_targets"]), dispatch["tree"])
        if int(proof["source"].rsplit(":", 1)[1]) < dispatch["attempt"]:
            return False
        for step in ("darwin", "native", "device", "simulator", "adapter"):
            if outputs.get(step) != ("success" if step in proof["steps"] else "skipped"):
                return False
    except (ValueError, TypeError, KeyError):
        return False
    return True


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
    if not mac_proof(selection, needs, env):
        return False
    required = {job for lane in selection for job in JOBS[lane]}
    try:
        if "apple" in selection:
            outputs = needs["classify"]["outputs"]
            roles = apple_targets.validate(json.loads(outputs["apple_targets"]), selection,
                                           json.loads(outputs["simulator"]), [])
            if (outputs["reviewed"] == "true" and
                    not {"ios-arm64", "adapter"} <= set(roles)):
                return False
            for job, needed in (("apple", apple_targets.IOS.intersection(roles)),
                                ("apple_adapter", "adapter" in roles)):
                if not needed:
                    required.remove(job)
                    if needs[job]["result"] != "skipped":
                        return False
        consumers = {"web_server", "headless", "mcp"}.intersection(selection)
        if "rnw" in selection or consumers:
            prefix = env["GITHUB_RUN_ID"] + ":" + env["GITHUB_SHA"] + ":"
            current = int(env["GITHUB_RUN_ATTEMPT"])
        if consumers:
            sdk = needs["sdk"]["outputs"]
            web = sdk["web_receipt"]
            proof = re.fullmatch(prefix + "([1-9][0-9]*):[0-9a-f]{64}", web)
            tree = json.loads(needs["classify"]["outputs"]["plan"])["tree"]
            identity = sdk["web_identity"]
            if (not proof or int(proof[1]) > current
                    or not re.fullmatch(r"[1-9]\d*:[0-9a-f]{64}:[0-9a-f]{40}", identity)
                    or identity.split(":")[0] != sdk["web_id"] or identity.split(":")[-1] != tree):
                return False
        if "windows-link" in json.loads(needs["classify"].get("outputs", {}).get("targets", "[]")):
            if "windows" not in selection or "rnw" in selection or needs["win_sdk"]["result"] != "skipped":
                return False
            required.remove("win_sdk")
            required.add("windows_native")
        if "rnw" in selection:
            both = "windows" in selection
            if both:
                required.remove("win_sdk")
                if needs.get("win_sdk", {}).get("result") != "skipped":
                    return False
            expected = r"windows\+rnw" if both else "rnw"
            tasks = json.loads(needs["classify"]["outputs"].get("targets", "[]"))
            if "native-link" in tasks and "rnw-link" not in tasks:
                if not both or "rn" in selection:
                    return False
                expected = r"windows\+native-link"
            proof = re.fullmatch(prefix + "([1-9][0-9]*):" + expected, needs["rnw"]["outputs"]["verified"])
            if not proof or int(proof[1]) > current:
                return False
        if "web_server" in selection and "headless" in selection:
            # mac_proof already required the installed-server step and Web digest.
            required.remove("web_server")
            if needs.get("web_server", {}).get("result") != "skipped":
                return False
        elif "web_server" in selection:
            if needs["web_server"]["outputs"]["verified"] != web:
                return False
    except (ValueError, TypeError, KeyError):
        return False
    return all(needs.get(job, {}).get("result") == "success" for job in required)


if __name__ == "__main__":
    try:
        selection = json.loads(os.environ["SELECTION"])
        needs = json.loads(os.environ["NEEDS"])
        targets.check_receipts(selection, needs, targets.identity(os.environ))
        ok = check(selection, needs)
    except (ValueError, TypeError, KeyError):
        ok = False
    print("PR gate:", "PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)
