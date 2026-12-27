"""Check the selected hosted Mac steps locally, then check their receipt at pr-gate."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from tools.ci import apple_build, apple_targets

TARGETS = {"native": "macos-arm64", "device": "ios-arm64", "simulator": "ios-simulator-arm64"}
UPLOADS = set(TARGETS) | {"adapter"}
HEADLESS = {"consumer", "download", "install", "server", "build", "tests"}
REFERENCE = {"reference", "adapter_node", "workspace", "adapter"}
ALL = {"darwin", "schedule", "early_device", *TARGETS} | HEADLESS | REFERENCE


def required(selection, simulator, roles):
    if simulator not in ("true", "false"):
        raise ValueError("Missing simulator selection")
    apple_targets.validate(roles, selection, simulator == "true", [])
    steps = {key for key, target in TARGETS.items() if target in roles}
    if "adapter" in roles:
        steps.update(REFERENCE)
    if "mac_host" in selection:
        steps.add("darwin")
    if "headless" in selection:
        steps.update(HEADLESS)
    if steps & {"device", "simulator", "tests"}:
        steps.add("schedule")
    if {"device", "simulator", "tests"} <= steps:
        steps.add("early_device")
    return steps


def validate(receipt, selected, simulator, web, env, roles, tree):
    expected = required(selected, simulator, roles)
    if not re.fullmatch("[0-9a-f]{40}", tree) or receipt["tree"] != tree or receipt["apple_targets"] != roles:
        raise ValueError("Wrong Mac tree or platform receipt")
    if not expected or receipt["steps"] != sorted(expected):
        raise ValueError("Incorrect hosted Mac selection")
    run, sha, attempt = (env["GITHUB_" + k] for k in ("RUN_ID", "SHA", "RUN_ATTEMPT"))
    if not (re.fullmatch("[1-9][0-9]*", run) and re.fullmatch("[0-9a-f]{40}", sha)
            and re.fullmatch("[1-9][0-9]*", attempt)):
        raise ValueError("Invalid workflow identity")
    # A successful upstream job may be reused after an unrelated capacity retry.
    prefix = f"{run}:{sha}:([1-9][0-9]*)"
    producer = re.fullmatch(prefix, receipt["source"])
    if not producer or int(producer[1]) > int(attempt):
        raise ValueError("Wrong hosted Mac attempt")
    ids = receipt["uploads"]
    if (not isinstance(ids, dict) or set(ids) != expected & UPLOADS or len(set(ids.values())) != len(ids)
            or any(not re.fullmatch("[1-9][0-9]*", value) for value in ids.values())):
        raise ValueError("Missing or duplicate Mac evidence")
    if "headless" in selected:
        archive = re.fullmatch(prefix + ":[0-9a-f]{64}", web)
        if not archive or int(archive[1]) > int(producer[1]) or receipt["web"] != web:
            raise ValueError("Wrong Web receipt for headless")
    elif receipt["web"]:
        raise ValueError("Unexpected Web input")


def files(root, exclude=None):
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob("*") if p.is_file() and p != exclude}


def recheck_schedule(steps, selected, env):
    # Re-open the same installed inputs, per-file counts and iOS results
    # after the CLI and browser consumers, immediately before publishing.
    if "schedule" not in selected:
        return
    from tools.ci import mac_schedule
    inputs = dict(env, EARLY_DEVICE=steps["early_device"]["outcome"],
                  DESKTOP_PAIR=steps.get("native", {}).get("outputs", {}).get("pair", ""))
    expected = set(selected).intersection(mac_schedule.IOS)
    if "tests" in selected:
        copy = steps["consumer"]["outputs"]
        inputs.update(NATIVE_PROOF=copy["proof"], NATIVE_SEAL=copy["seal"])
        expected.update(("headless", "browser"))
    _, completed = mac_schedule.verify_schedule(inputs)
    if completed != expected:
        raise ValueError("Unexpected scheduled Mac results")


def verify_files(out, adapter, selected, env, tree):
    seen = set()
    for step, target in TARGETS.items():
        if step not in selected:
            continue
        data = json.loads((out / f"ci-native-evidence-{target}.json").read_text())
        expected = dict(format="axiom-ci-native-verification-v1", target=target,
                        source_revision=env["GITHUB_SHA"], run_id=env["GITHUB_RUN_ID"],
                        run_attempt=env["GITHUB_RUN_ATTEMPT"], qualification="NOT_QUALIFIED")
        proof = data["apple"]
        if (data["tree"] != tree or proof["platform"] != apple_build.SDK[target][1]
                or proof["arch"] != "arm64" or proof["configuration"] != "Release" or not proof["sdk_build"]
                or proof["pch"] != apple_build.MODULES or proof["pch_users"] < len(apple_build.MODULES)
                or proof["cache"] not in ("job-local", "cold")
                or not re.fullmatch("[0-9a-f]{64}", proof["toolchain"]) or proof["toolchain"] in seen):
            raise ValueError(f"Incorrect compiler or platform evidence for {target}")
        seen.add(proof["toolchain"])
        if (any(data.get(k) != v for k, v in expected.items()) or not data["files"]
                or data["files"] != files(out / f"ci-native-install-{target}")):
            raise ValueError(f"Wrong native evidence for {target}")
    if "adapter" in selected:
        manifest = adapter / "manifest.json"
        data = json.loads(manifest.read_text())
        entries = {f["path"]: f["sha256"] for f in data["files"]}
        if (data["format"] != "axiom-platform-apple-evidence-manifest-v1"
                or data["sourceCommit"] != env["GITHUB_SHA"] or data["targets"] != ["ios", "ipados"]
                or len(entries) != len(data["files"]) or entries != files(adapter, manifest)):
            raise ValueError("Wrong Apple adapter evidence")
        for target in data["targets"]:
            summary = json.loads((adapter / target / "summary.json").read_text())
            if (summary["sourceCommit"] != env["GITHUB_SHA"] or summary["physicalExecution"] is not False
                    or summary["executionKind"] != "logical-reference" or summary["applicableCount"] <= 0):
                raise ValueError("Wrong Apple reference summary")
    if "tests" in selected:
        from tools.ci import mac_consumers, mac_schedule
        tasks = json.loads(env["PR_TARGETS"]) if "PR_TARGETS" in env else sorted(mac_consumers.ALL)
        chosen = mac_consumers.validate(tasks, ["headless"])
        minimum = sum(mac_consumers.SUITES[t][1] for t in chosen if t in mac_consumers.SUITES)
        mac_schedule.check_tap((out / "headless.tap").read_text(), minimum)


def collect(steps, selection, simulator, web, env, roles, tree):
    expected = required(selection, simulator, roles)
    for name in ALL | {key + "_upload" for key in UPLOADS}:
        needed = name.removesuffix("_upload") in expected
        if steps[name]["outcome"] != ("success" if needed else "skipped"):
            raise ValueError(f"Unexpected step outcome for {name}")
    source = ":".join(env["GITHUB_" + k] for k in ("RUN_ID", "SHA", "RUN_ATTEMPT"))
    if "headless" in selection and steps["consumer"]["outputs"]["proof"] != source:
        raise ValueError("Wrong signed consumer source")
    receipt = dict(source=source, tree=tree, apple_targets=roles, steps=sorted(k for k in ALL if steps[k]["outcome"] == "success"),
                   uploads={k: steps[k + "_upload"]["outputs"]["artifact-id"] for k in expected & UPLOADS},
                   web=steps["install"]["outputs"]["web"] if "headless" in selection else "")
    validate(receipt, selection, simulator, web, env, roles, tree)
    return receipt


if __name__ == "__main__":
    if subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip() != os.environ["GITHUB_SHA"]:
        raise SystemExit("Mac checkout mismatch")
    steps = json.loads(os.environ["STEPS"])
    proof = collect(steps, json.loads(os.environ["SELECTION"]),
                    os.environ["SIMULATOR"], os.environ["WEB_RECEIPT"], os.environ,
                    json.loads(os.environ["APPLE_TARGETS"]),
                    subprocess.check_output(["git", "rev-parse", "HEAD^{tree}"], text=True).strip())
    verify_files(Path("out"), Path(os.environ["RUNNER_TEMP"]) / "apple-reference/verification/evidence/g0/gt-g0-13",
                 proof["steps"], os.environ, proof["tree"])
    recheck_schedule(steps, proof["steps"], os.environ)
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        print("evidence=" + json.dumps(proof, separators=(",", ":")), file=output)
