"""PR plan comparison. Historical revisions are Git data, never imported."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

if __package__:
    from . import apple_targets, classify, targets, version_scope
else:
    import apple_targets
    import classify
    import targets
    import version_scope

POLICY = Path(__file__).with_name("policy")
TEST = "tools/release/tests/test_wecom_release.py"
FORMAL = ".github/workflows/sdk-execute.yml"
SENDER = "tools/release/wecom_release.py"


def git(*args):
    return subprocess.check_output(["git", *args])


def revision(ref):
    return git("rev-parse", "--verify", ref + "^{commit}").decode().strip()


def fingerprint(ref, paths):
    """Bind names, regular-file modes and complete contents, including tests."""
    digest = hashlib.sha256()
    for path in sorted(paths):
        entry = git("ls-tree", "-z", ref, "--", path)
        if not entry.startswith(b"100644 blob ") or entry.count(b"\0") != 1:
            raise ValueError("missing or nonregular release input")
        digest.update(path.encode() + b"\0" + hashlib.sha256(git("show", ref + ":" + path)).digest())
    return digest.hexdigest()


def changed_planner_modes(refs, paths):
    """Absence on either side is OK. Scripts and data must stay regular files."""
    if not paths:
        return set()
    changed = set()
    for ref in sorted(set(refs)):
        for entry in git("ls-tree", "-z", ref, "--", *paths).split(b"\0"):
            if entry and not entry.startswith(b"100644 blob "):
                changed.add(entry.split(b"\t", 1)[1].decode())
    return changed


def notice(old, new, paths):
    workflows = [p for p in paths if re.fullmatch(r"\.github/workflows/[\w-]+\.yml", p)]
    scripts = [p for p in paths if re.fullmatch(r"tools/release/\w+\.py", p)]
    if TEST not in paths or len(workflows) != 1 or len(scripts) != 1:
        return None
    workflow, script = workflows[0], scripts[0]
    pair = [workflow, script]
    if not git("ls-tree", old, "--", *pair):
        absent, present = old, new
    elif not git("ls-tree", new, "--", *pair):
        absent, present = new, old
    else:
        return None
    # Only a previously reviewed complete transition may add/remove tests.
    shared = [TEST, SENDER, FORMAL, "tools/release/registry_receipt.py"]
    source = git("show", present + ":" + script).decode()
    imports = re.findall(r"from tools.release import (\w+)", source)
    shared.extend("tools/release/" + name + ".py" for name in set(imports) - {"wecom_release"})
    proof = fingerprint(absent, shared) + ":" + fingerprint(present, shared + pair)
    if proof not in (POLICY / "notices.txt").read_text().splitlines():
        return None
    for ref in (absent, present):
        result = subprocess.run(["git", "grep", "-l", "-z", "-F", "-e", Path(script).stem,
                                 "-e", Path(workflow).name, ref, "--"],
                                stdout=subprocess.PIPE)
        expected = {ref + ":" + p for p in pair + [TEST]} if ref == present else set()
        if result.returncode not in (0, 1) or set(result.stdout.decode().split("\0")[:-1]) != expected:
            return None
    return dict(paths=pair + [TEST], direction="add" if present == new else "delete", proof=proof)


def _historical(base, head, merge, count=None, mode="enabled", *, local=False, frozen=False):
    # Frozen corpus checks must continue to use the policy that recorded it.
    if frozen:
        if __package__:
            from . import legacy_classify as classify
        else:
            import legacy_classify as classify
    else:
        if __package__:
            from . import classify
        else:
            import classify
    if mode not in {"legacy", "compare", "enabled"}:
        raise ValueError("unknown rollout mode")
    base, head, merge = map(revision, (base, head, merge))
    if git("show", "-s", "--format=%P", merge).decode().split() != [base, head]:
        raise ValueError("tested merge parents do not match event")
    ancestor = classify.find_merge_base(base, head)
    old = classify.plan(base, head, count)
    incomplete = not old["reasons"] or any("path" not in r for r in old["reasons"])
    if incomplete:
        # Recover whatever Git can enumerate, retaining its known owners and
        # adding Web for the part the event count could not establish.
        recovered = classify.plan(base, head, None)
        if any("path" not in r for r in recovered["reasons"]):
            recovered["reasons"] = []
        old = recovered
        old["selected"] = sorted(set(old["selected"]) | {"web"})
    paths = [r["path"] for r in old["reasons"]]

    policy = sorted(p for p in paths if p.startswith("tools/ci/") or p in targets.EXECUTORS)
    modes = targets.configuration()
    tasks = set()
    replay_inputs = sorted(classify.PR_PLAN_INPUTS.intersection(paths))
    mode_changes = changed_planner_modes((ancestor, head, base, merge), replay_inputs)
    fallback = ["incomplete diff: Web fallback"] if incomplete else []
    if policy:
        fallback.append("policy change: baseline floor")
    unknown = [r["path"] for r in old["reasons"]
               if r["rule"] == "unknown path, Web fallback" or
               (frozen and set(r["lanes"]) == classify.LANES)]
    if unknown:
        fallback.append("unclassified: Web fallback" if not frozen else "unclassified: full coverage")
    proof = None
    if TEST in paths:
        try:
            proof = notice(ancestor, head, paths)
            if proof and notice(base, merge, paths) != proof:
                proof = None
        except (ValueError, subprocess.CalledProcessError):
            proof = None
        if not proof:
            fallback.append("no reviewed notification transition")
    # A concurrent base update can invalidate a previously clean version sync.
    versions = {r["path"] for r in old["reasons"] if r["rule"] == "reproduced patch metadata"}
    if versions and versions != version_scope.reconstructed(paths, base, merge, patch_only=frozen):
        fallback.append("merged metadata differs from deterministic reconstruction")
    else:
        versions.clear()
    required = set()
    held = set()
    candidate = {"web"} if incomplete else set()
    status = git("diff", "--name-status", "-M", "-z", ancestor, head, "--").decode().split("\0")
    reductions = (mode == "enabled" and not policy and (not frozen or not unknown) and
                  len(status) == 2 * len(paths) + 1 and all(s == "M" for s in status[:-1:2])
                  and not git("diff", "--summary", ancestor, head, "--")
                  and not git("diff", "--summary", base, merge, "--"))
    if local:
        for item in old["reasons"]:
            if local_demo(item["path"]) and item["rule"] != "reproduced patch metadata":
                item.update(lanes=["ci"], rule="local Demo only")
        old["selected"] = sorted({lane for item in old["reasons"] for lane in item["lanes"]})
        old["simulator"] = classify.needs_simulator([p for p in paths if not local_demo(p)])
    for item in old["reasons"]:
        path = item["path"]
        checks = set(item["lanes"])
        reason = item["rule"]
        if local and local_demo(path) and reason != "reproduced patch metadata":
            item.update(candidate=["ci"], explanation=reason)
            candidate.add("ci")
            continue
        if path in versions:
            checks.update(classify.classify([path]))
            reason = "merge reconstruction failed; keep consumer checks"
        if proof and path in proof["paths"]:
            checks = {"ci", "release"}
            reason = "reviewed dispatch, sender and paired mock suite: " + proof["direction"]
        if path == ".github/workflows/pr-gate.yml":
            # The gate's read-only contract is enforced by test_scope. Never
            # treat a write grant or a privileged trigger as a planner edit.
            workflow = git("show", merge + ":" + path)
            if re.search(rb"""(?:\bpull_request_target\b|:\s*['"]?write(?:-all)?\b)""", workflow):
                checks.update(classify.LANES)
                reason = "PR gate privilege change; require all checks"
                fallback.append(reason)
        if path in mode_changes:
            checks.update(classify.LANES)
            reason = "unexpected planner file type or permissions; require all checks"
            fallback.append(reason)
        if path.startswith("docs/") and not path.endswith(".md"):
            checks |= {"docs", "ci"}
            reason = "machine-readable documentation or executable input"
            if path.endswith((".cpp", ".py", ".sh", ".js", ".ts", ".h", ".hpp", ".mjs")):
                checks |= classify.CORE
        if path.startswith((".aegis/materialized/FC-08/", "tests/fc08/", "tools/fc08/")):
            checks.add("ci")
            reason = "FC08 pinned inputs and source audit"
        if path == FORMAL or path == SENDER:
            checks |= {"ci", "release"}
            reason = "shared publication contract"
        if path in ("demos/web/serve.py", "verification/sdk_js/test_server.py"):
            checks.update({"web", "web_server"})
            reason = "Linux installed server startup and Web receipt"
            if frozen:
                checks.add("headless")  # historical Darwin server consumer
        if item["rule"] != "reproduced patch metadata" or path in versions:
            checks, additions, route = targets.resolve(
                path, checks, (base, ancestor, head, merge), modes,
                not policy and (not frozen or not unknown), apple_enabled=mode == "enabled", frozen=frozen)
            if route:
                item["target_rule"] = route
                # Keep additions local until their consumer edges are resolved.
                reason = route["owner"] + ": " + route["decision"]
                if route["rollout"] == "compare":
                    held.update(item["lanes"])
                    fallback.append("comparison only: " + route["owner"])
            if not frozen and path in ("CMakeLists.txt", "sdk/native/CMakeLists.txt",
                                       "sdk/native/tests/android_preview_test.cpp"):
                # The preview executable is an Android CI obligation even when
                # these paths keep their conservative owner and broader floor.
                checks.add("android")
                additions.add("jni")
            if not frozen and item["rule"] == "reviewed handoff rotation":
                # Run SDKAppleHost on the actual handoff tree in both planners.
                additions.update(targets.expand_tasks({"metal", "apple-host"}))
                reason = "reviewed handoff rotation requires SDKAppleHost execution"
            suites = targets.mac_consumers.route(
                git, (base, ancestor, head, merge), item, checks, additions, reductions)
            additions.update(suites)
            for task in targets.expand_tasks(additions):
                checks.update(targets.TASKS[task][1].split())
            if "target_rule" in item:
                item["target_rule"]["tasks"] = sorted(additions)
            tasks.update(additions)
        required.update(checks - set(item["lanes"]))
        item.update(candidate=sorted(checks), explanation=reason)
        candidate.update(checks)
    if "native-link" in tasks and any(
            "rnw" in item["candidate"] and "native-link" not in item.get("target_rule", {}).get("tasks", [])
            for item in old["reasons"]):
        # Standalone consumers (e.g. Live transport) may require the host
        # without requesting the RN package tests. Never replace that host.
        candidate.add("rn")
        required.add("rn")
        tasks.add("rnw-link")
        fallback.append("independent RNW consumer requires the complete host")
    if frozen and "web_server" in candidate and candidate & {"apple", "mac_host", "macos", "cli"}:
        candidate.add("headless")
        required.add("headless")
    if "cli" in candidate and "headless" not in candidate:
        candidate.add("macos")
        required.add("macos")
    baseline = set(old["selected"])
    if not candidate or not candidate <= classify.LANES:
        raise ValueError("invalid candidate lanes")
    active = mode == "enabled" and not policy and (not frozen or not unknown)
    selected = candidate | held if active else baseline | required
    # Compare/rollback must retain newly discovered obligations, too.
    if mode != "enabled":
        fallback.append("baseline dispatch: " + mode)
    if mode == "legacy":
        candidate = selected
    if not reductions and "headless" in selected:
        tasks.update(targets.mac_consumers.ALL)
    tasks = targets.combine(selected, tasks)
    if frozen:
        # These Python checks used to run within the Mac CLI CTest target.
        tasks = [task for task in tasks if task != "cli-posix"]
    simulator = old["simulator"] or bool({"apple-build", "rn-apple", "rn-ios"} & set(tasks))
    if ("apple" in selected and not simulator and not apple_targets.ordinary_sources(
            git, (base, ancestor, head, merge), old["reasons"])):
        simulator = True
        fallback.append("unproven ordinary Apple source edit: keep simulator")
    roles = apple_targets.plan(selected, tasks, old["reasons"], simulator, active)
    if active or "apple" in selected:
        simulator = apple_targets.SIM in roles
    apple_targets.validate(roles, selected, simulator, tasks)
    return dict(base=base, head=head, ancestor=ancestor, merge=merge,
                changed_count=count, status=status[:-1],
                replay_inputs=replay_inputs, targets=tasks, groups=targets.groups(tasks),
                target_policy=targets.digest(), module_modes=modes,
                execution={t: targets.TASKS[t] for t in tasks},
                evidence={"ci": "workflow lint, routing, ABI and FC08 contracts",
                          "release": "release and desktop contract suites",
                          "headless": "Linux installed Web and Mac native consumer receipts"},
                tree=git("rev-parse", merge + "^{tree}").decode().strip(),
                base_ci_tree=git("rev-parse", base + ":tools/ci").decode().strip(),
                planner=hashlib.sha256(b"".join(p.read_bytes() for p in (
                    Path(__file__), Path(classify.__file__), POLICY / "notices.txt",
                    POLICY.parent / "version_scope.py", Path(version_scope.changelist.__file__)))).hexdigest(),
                baseline=sorted(baseline), candidate=sorted(candidate),
                added=sorted(candidate - baseline), removed=sorted(baseline - candidate),
                unknown=unknown, fallback=fallback, notice=proof, mode=mode,
                selected=sorted(selected), reasons=old["reasons"],
                simulator=simulator, apple_targets=roles,
                mac=classify.mac_mode(selected))


def local_demo(path):
    return path.startswith(("sdk/react-native/", "sdk/react-native-ios/", "sdk/react-native-macos/",
                            "sdk/react-native-android/", "sdk/react-native-windows/", "demos/react-native/",
                            "verification/sdk_rn_", "verification/sdk_react_native_", "tools/windows-remote/")) or path in {
        "tools/release/rn_demo.py", "tools/release/tests/local_demo_hosts.py",
        "tools/release/tests/test_windows_remote_package.py", "tools/release/tests/local_windows_remote_package.py",
        "tools/release/tests/local_native_package.py"}


def compare(base, head, merge, count=None, mode="enabled"):
    """Project legacy ownership onto supported consumers before adding the trusted floor."""
    plan = _historical(base, head, merge, count, mode, local=True)
    retired = {"rn", "rnw", "windows_remote"}
    selected = set(plan["selected"])
    tasks = {t for t in plan["targets"] if not t.startswith(("rn-", "rnw-"))}
    if "native-link" in tasks or ("windows" in selected and "rnw" in selected):
        tasks.discard("native-link")
        tasks.add("windows-link")
    if "commands" in tasks:
        tasks.remove("commands")
        tasks.add("command-contract")
    for field in ("selected", "candidate", "baseline"):
        plan[field] = sorted(set(plan[field]) - retired or {"ci"})
    for item in plan["reasons"]:
        for key in ("lanes", "candidate"):
            item[key] = sorted(set(item[key]) - retired or {"ci"})
        if "target_rule" in item:
            item["target_rule"]["tasks"] = sorted(set(item["target_rule"]["tasks"]) & tasks)
    selected = set(plan["selected"])
    tasks = targets.combine(selected, tasks)
    plan.update(targets=tasks, groups=targets.groups(tasks), execution={t: targets.TASKS[t] for t in tasks},
                added=sorted(set(plan["candidate"]) - set(plan["baseline"])),
                removed=sorted(set(plan["baseline"]) - set(plan["candidate"])), mac=classify.mac_mode(selected))
    return plan


def version_pr_plan(plan, event):
    """Narrow the ordinary consumer plan only for an exact SDK version PR."""
    try:
        pr = event["pull_request"]
        repo = event["repository"]["full_name"]
        if (repo != "Mostorm-Labs/axiom" or pr["base"]["ref"] != "main"
                or pr["head"]["repo"]["full_name"] != repo):
            return plan
        identity = json.loads(git("show", plan["head"] + ":sdk/version.json"))
        previous = json.loads(git("show", plan["ancestor"] + ":sdk/version.json"))
        version, old = identity.get("version"), previous.get("version")
        if (not isinstance(version, str) or not re.fullmatch(version_scope.SEMVER, version)
                or not isinstance(old, str) or not re.fullmatch(version_scope.SEMVER, old)
                or type(identity.get("buildNumber")) is not int or identity["buildNumber"] != 0
                or tuple(map(int, version.split("."))) <= tuple(map(int, old.split(".")))):
            return plan
        paths = {item["path"] for item in plan["reasons"]}
        note = version_scope.changelist.path(version)
        # Include both the submitted changes and the actual merge. An advanced
        # base, incomplete event diff or extra merge change cannot lose checks.
        if (version_scope.VERSION not in paths
                or (plan.get("changed_count") is not None and int(plan["changed_count"]) != len(paths))
                or not version_scope.synchronized(paths, plan["ancestor"], plan["head"])
                or (note in paths and git("rev-parse", plan["head"] + ":" + note)
                    != git("rev-parse", plan["merge"] + ":" + note))
                or json.loads(git("show", plan["merge"] + ":sdk/version.json")) != identity
                or set(classify.diff_paths(plan["base"], plan["merge"], len(paths))) != paths
                or not version_scope.synchronized(paths, plan["base"], plan["merge"])):
            return plan
    except (KeyError, TypeError, ValueError, subprocess.SubprocessError):
        return plan
    result = dict(plan)
    result.update(selected=["identity"], candidate=["identity"], targets=[], groups=[], execution={},
                  simulator=False, apple_targets=[], mac="none", version_pr=True)
    result["added"] = sorted({"identity"} - set(plan["baseline"]))
    result["removed"] = sorted(set(plan["baseline"]) - {"identity"})
    return result


def require_version_note(plan):
    """Fail malformed version-only submissions before dispatching any builds."""
    paths = {item["path"] for item in plan["reasons"]}
    if (version_scope.VERSION not in paths or plan.get("version_pr")
            or any(p not in version_scope.CANDIDATES and not p.startswith("docs/release-notes/") for p in paths)):
        return
    old, new = [json.loads(version_scope.blob(plan[k], version_scope.VERSION))["version"]
                for k in ("ancestor", "head")]
    if old != new:
        version_scope.changelist.at(plan["head"], new)
        raise ValueError("版本 PR 必须一次提交完整版本同步和匹配的中文更新说明，请核对 docs/sdk-version-pr.md")


def apply_floor(result, floor):
    """Use the trusted plan for the same diff, including pre-planner bases."""
    for key in ("base", "head", "ancestor", "merge", "tree"):
        if key in floor and floor[key] != result[key]:
            raise ValueError("stale trusted " + key)
    required = set(floor["selected"])
    if not required or not required <= classify.LANES or type(floor["simulator"]) is not bool:
        raise ValueError("invalid trusted floor")
    reasons = {item["path"]: item for item in floor["reasons"]}
    if set(reasons) != {item["path"] for item in result["reasons"]}:
        raise ValueError("trusted and candidate paths disagree")
    for item in result["reasons"]:
        original = reasons[item["path"]]
        item["rule"], item["lanes"] = original["rule"], original["lanes"]
    # Keep both the proposed delta and the actual, non-reducible dispatch
    # visible. In particular the first installation has no trusted impact.py.
    result["baseline"] = floor.get("baseline", floor["selected"])
    result["trusted"] = sorted(required)
    result["added"] = sorted(set(result["candidate"]) - set(result["baseline"]))
    result["removed"] = sorted(set(result["baseline"]) - set(result["candidate"]))
    result["floor_kept"] = sorted(required - set(result["candidate"]))
    result["selected"] = sorted(required.union(result["selected"]))
    protected_tasks = set(floor.get("targets", []))
    # A legacy executor runs the original probes, including the host build.
    if "rnw" in required and "windows-link" in result["targets"]:
        result["targets"].remove("windows-link")
        protected_tasks.add("native-link")
    if "commands" in protected_tasks and "command-contract" in result["targets"]:
        result["targets"].remove("command-contract")
    targets.mac_consumers.complete(protected_tasks, required)
    result["targets"] = targets.combine(set(result["selected"]), set(result["targets"]) | protected_tasks)
    result["groups"] = targets.groups(result["targets"])
    result["execution"] = {t: targets.TASKS[t] for t in result["targets"]}
    legacy = apple_targets.legacy(required, floor["simulator"])
    protected = floor.get("apple_targets", sorted(legacy))
    apple_targets.validate(protected, required, floor["simulator"], floor.get("targets", []))
    result["trusted_apple_targets"] = protected
    result["apple_targets"] = sorted(set(result["apple_targets"]) | set(protected))
    result["simulator"] |= floor["simulator"]
    apple_targets.validate(result["apple_targets"], result["selected"], result["simulator"], result["targets"])
    result["mac"] = classify.mac_mode(set(result["selected"]))
    result["fallback"].append("bootstrap or policy change: union with trusted base")
    return result



def pr_dispatch(plan):
    # Project historical obligations to the supported PR executors.
    result = dict(plan)
    selected = set(plan["selected"])
    if selected & {"apple", "macos", "mac_host"}:
        selected.add("core")
    if "headless" in selected:
        selected.add("web")
    selected -= {"apple", "macos", "mac_host", "headless"}
    tasks = {t for t in plan.get("targets", []) if targets.TASKS[t][0] != "mac" and t != "cli-posix"}
    # Preserve the render obligation even for a test-only change whose sole
    # historical executor was a Mac. Explicitly cover new/unclassified drivers.
    if not plan.get("version_pr") and (
            "core" in selected or any(t.startswith("render-") for t in plan.get("targets", []))
            or any(item["path"].startswith(("runtime/", "verification/fixtures/g5/"))
                   or item["path"] in {"CMakeLists.txt", "cmake/AxiomRenderMemoryBudget.cmake", "tools/ci/g5.py", "tools/ci/g5_modes.py",
                                       "tools/ci/render_checks.cmake", "tools/ci/checked_ctest.py",
                                       "tools/ci/target_checks.py", ".github/workflows/pr-gate.yml"}
                   for item in plan.get("reasons", []))):
        tasks.update(("g5-linux", "g5-windows"))
    result.update(selected=sorted(selected or {"ci"}), targets=targets.validate(sorted(tasks), selected),
                  simulator=False, apple_targets=[], mac="none")
    result["groups"] = targets.groups(result["targets"])
    result["execution"] = {t: plan.get("execution", {}).get(t, list(targets.TASKS[t]))
                           for t in result["targets"]}
    return result


def history(path):
    with path.open() as stream:
        rows = list(csv.DictReader(stream, delimiter="\t"))
    cases = {row["merge"]: row for row in rows}
    if (len(cases) != len(rows) or len(cases) < 30
            or len({row["pr"] for row in rows}) != len(rows)
            or any(not re.fullmatch("[0-9a-f]{40}", rev) for rev in cases)):
        raise ValueError("incomplete or invalid historical replay corpus")
    return cases


def frozen_targets(row):
    value = row.get("minimum_targets", "-")
    return [] if value == "-" else value.split(",")


def replay(trusted_history=None):
    cases = history(POLICY / "history.tsv")
    if trusted_history:
        for merge, prior in history(trusted_history).items():
            current = cases.get(merge)
            if (not current or any(current.get(k) != v for k, v in prior.items()
                                   if k not in ("minimum", "minimum_targets"))
                    or not set(frozen_targets(prior)) <= set(frozen_targets(current))
                    or not set(prior["minimum"].split(",")) <= set(current["minimum"].split(","))):
                raise ValueError("missing trusted replay coverage for " + merge)
    for merge, case in cases.items():
        count = None if case["event_count"] == "-" else int(case["event_count"])
        report = _historical(merge + "^1", merge + "^2", merge, count, frozen=True)
        if case["tested_tree"] not in ("-", report["tree"]):
            raise ValueError("observed merge tree mismatch")
        observed = set(case["observed"].split(","))
        report["baseline_only"] = sorted(set(report["baseline"]) - observed) if case["run"] != "-" else None
        report["observed_only"] = sorted(observed - set(report["baseline"])) if case["run"] != "-" else None
        if (case["minimum"].split(",") != report["selected"]
                or "minimum_targets" not in case or frozen_targets(case) != report["targets"]):
            raise ValueError("unexpected checks for " + case["pr"])
        current = compare(merge + "^1", merge + "^2", merge, count)
        if set(current["selected"]) & {"rn", "rnw", "windows_remote"} or any(
                t.startswith(("rn-", "rnw-")) for t in current["targets"]):
            raise ValueError("local Demo escaped into CI")
        print(json.dumps(dict(case=case, plan=current, historical=report["selected"])))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--replay", action="store_true")
    parser.add_argument("--trusted-history", type=Path)
    parser.add_argument("--mode", choices=["legacy", "compare", "enabled"], default=(POLICY / "mode").read_text().strip())
    parser.add_argument("--floor", type=Path)
    parser.add_argument("refs", nargs="*")
    args = parser.parse_args()
    if args.replay:
        replay(args.trusted_history)
    else:
        result = compare(*args.refs, mode=args.mode)
        if args.floor:
            apply_floor(result, json.loads(args.floor.read_text()))
        if os.environ.get("GITHUB_EVENT_NAME") == "pull_request":
            with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as event_file:
                event = json.load(event_file)
                result = version_pr_plan(result, event)
                if (event["pull_request"]["base"]["ref"] == "main" and
                        event["pull_request"]["head"]["repo"]["full_name"] == "Mostorm-Labs/axiom"):
                    require_version_note(result)
                result = pr_dispatch(result)
        print(json.dumps(result))
