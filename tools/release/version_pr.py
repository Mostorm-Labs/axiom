"""Read-only checks shared by the version PR, trusted operator and tag verifier."""
import base64
from datetime import datetime, timedelta, timezone
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from tools.release import registry_preflight as registry
from tools.release.registry_receipt import RID, TTL, api


def require(ok):
    if not ok:
        raise ValueError("Invalid version PR evidence")


ROTATION = (".github/workflows/sdk-execute.yml", ".github/workflows/sdk-preview-release.yml",
            "tools/release/tests/release-entry.test.cjs")
CONTROL = {ROTATION[0], "tools/release/version_pr.py", "tools/release/continuation.py", "tools/release/trusted_pin.py",
           "tools/release/tests/test_version_pr.py", "tools/ci/classify.py", "docs/sdk-version-pr.md"}


def renewal(pr):
    return pr["head"]["ref"].startswith("release-review/v")


def identity(pr, version):
    if renewal(pr):
        require(version == "2.12.1" and owner(pr["user"]))
    branch = "release-review/v2.12.1-verified" if renewal(pr) else "release/v" + version
    require(pr["base"]["ref"] == "main" and pr["head"]["ref"] == branch
            and pr["title"] == "Axiom SDK v" + version
            and pr["base"]["repo"]["id"] == pr["head"]["repo"]["id"] == RID
            and pr["draft"] is False)


def candidate(base, current, pr):
    from tools.ci.version_scope import validate_checkout
    validate_checkout()
    version = current["version"]
    require(current["buildNumber"] == 0)
    if renewal(pr):
        require(base == current)
    else:
        require(tuple(map(int, version.split("."))) > tuple(map(int, base["version"].split("."))))
    identity(pr, version)
    require(registry.coordinates() == {registry.WEB: version, registry.PROTOCOL: version})
    suffix = version.replace(".", "")
    workflows = Path(".github/workflows")
    execute = (workflows / "sdk-execute.yml").read_text()
    wrapper = (workflows / "sdk-preview-release.yml").read_text()
    slot, = re.findall(r"^      (AXIOM_XFER_" + suffix + r"_[0-9A-F]{32}):$", execute, re.M)
    require(wrapper.count("      " + slot + ": ${{ secrets." + slot + " }}") == 1
            and all("axiom-" + role + "-" + suffix in execute for role in ("verify", "release", "transfer"))
            and "refs/tags/v" + version in (workflows / "sdk-route.yml").read_text())


def preflight():
    pr = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text())["pull_request"]
    base = pr["base"]["sha"]
    parents = subprocess.check_output(["git", "rev-parse", "HEAD", "HEAD^1", "HEAD^2"], text=True).split()
    require(parents == [os.environ["GITHUB_SHA"], base, pr["head"]["sha"]])
    previous = json.loads(subprocess.check_output(["git", "show", base + ":sdk/version.json"]))
    current = json.loads(Path("sdk/version.json").read_text())
    if renewal(pr) or previous["version"] != current["version"] or pr["head"]["ref"].startswith("release/v"):
        candidate(previous, current, pr)
        from tools.release.continuation import check_workflows
        check_workflows(base, parents[0], 'v' + current['version'])


def no_objections(reviews):
    decisions = {}
    for review in sorted(reviews, key=lambda r: r["id"]):
        if review["state"] in ("COMMENTED", "PENDING"):
            continue
        require(review["state"] in ("APPROVED", "CHANGES_REQUESTED", "DISMISSED"))
        decisions[review["user"]["id"]] = review
    require(not any(r["state"] == "CHANGES_REQUESTED" for r in decisions.values()))
    return decisions


def independent(pr, head, reviews):
    decisions = no_objections(reviews)
    return any(r["state"] == "APPROVED" and r["commit_id"] == head
                and r["author_association"] in ("OWNER", "MEMBER", "COLLABORATOR")
                and r["user"]["type"] == "User" and uid != pr["user"]["id"]
                and (not pr["merged"] or utc(r["submitted_at"]) < utc(pr["merged_at"]))
                for uid, r in decisions.items())


def validation(number, base, head, tested, checks):
    runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + head + "&per_page=100")
    require(runs["total_count"] == len(runs["workflow_runs"]))
    run = max(runs["workflow_runs"], key=lambda r: r["run_number"])
    if checks is None:
        checks = run["id"]
    require(run["id"] == checks and run["run_attempt"] == 1 and run["head_sha"] == head
            and run["repository"]["id"] == run["head_repository"]["id"] == RID
            and run["status"] == "completed" and run["conclusion"] == "success"
            and run["display_title"].startswith(f"verify #{number} main {base} {tested} "))
    jobs = api(f"actions/runs/{checks}/attempts/1/jobs?per_page=100")
    require(jobs["total_count"] == len(jobs["jobs"]))
    if number in (318, 319, 320, 321, 322, 324, 325):
        # Pinned CI-only and scheduler plans lack a release lane.
        expected = {
            318: (CONTROL_MERGE, ROUTE_HEAD, ROUTE_TESTED, ROUTE_RUN, 343, 3, 163110395143),
            319: (ROUTE_MERGE, DETAIL_HEAD, DETAIL_TESTED, DETAIL_RUN, 345, 2, 163119659145),
            320: (DETAIL_MERGE, DECISION_HEAD, DECISION_TESTED, DECISION_RUN, 347, 2, 163133103378),
            322: (PERF_MERGE, SCHED_HEAD, SCHED_TESTED, SCHED_RUN, 359, 2, 163231097544),
            324: (SCHED_MERGE, ROTATION_HEAD, ROTATION_TESTED, ROTATION_RUN, 360, 2, 163233007112),
            325: (ROTATION_MERGE, HOST_HEAD, HOST_TESTED, HOST_RUN, 361, 2, 163239526137),
            321: (DECISION_MERGE, CA_HEAD, CA_TESTED, CA_RUN, 349, 2, 163155794531),
        }
        prior, tip, merge, run_id, sequence, count, gate = expected[number]
        require((base, head, tested, checks) == (prior, tip, merge, run_id)
                and runs["total_count"] == 1 and run["run_number"] == sequence
                and run["display_title"] == f"verify #{number} main {base} {tested} {count} hosted"
                and jobs["total_count"] == {321: 60, 322: 83}.get(number, 37))
        passed = [j for j in jobs["jobs"] if j["conclusion"] != "skipped"]
        if number in (322, 324, 325):
            artifact, digest, expected_jobs = NEW_PLANS[number]
            plan = api(f"actions/artifacts/{artifact}")
            require(plan["id"] == artifact and plan["name"] == "pr-plan-1" and not plan["expired"]
                    and plan["workflow_run"]["id"] == checks and plan["workflow_run"]["head_sha"] == head
                    and plan["digest"] == digest)
            require(len(passed) == len(expected_jobs) and {j["name"]: j["id"] for j in passed} == expected_jobs)
        elif number == 321:
            plan = api("actions/artifacts/18225492412")
            require(plan["id"] == 18225492412 and plan["name"] == "pr-plan-1" and not plan["expired"]
                    and plan["workflow_run"]["id"] == checks and plan["workflow_run"]["head_sha"] == head
                    and plan["digest"] == CA_PLAN_DIGEST)
            require(len(passed) == 9 and {j["name"]: j["id"] for j in passed} == CA_JOBS)
        else:
            require(len(passed) == 3 and {j["name"] for j in passed} == {"classify", "ci", "pr-gate"})
        for job in passed:
            require(job["run_id"] == checks and job["run_attempt"] == 1
                    and job["head_sha"] == head and job["conclusion"] == "success")
            if job["name"] == "pr-gate":
                step, = [x for x in job["steps"] if x["name"] == "Validate selected jobs"]
                require(job["id"] == gate and step["conclusion"] == "success")
        return run, jobs["jobs"]
    for name in ("release", "pr-gate"):
        job, = [j for j in jobs["jobs"] if j["name"] == name]
        require(job["run_id"] == checks and job["head_sha"] == head and job["conclusion"] == "success")
        if name == "release":
            step, = [s for s in job["steps"] if s["name"] == "Validate version PR"]
            require(step["conclusion"] == "success")
    return run, jobs["jobs"]


OWNER_ID = 136231429
OWNER_VERSION = "2.10.12"
OWNER_PR = 278


def owner(user):
    return user["id"] == OWNER_ID and user["login"] == "luckievan" and user["type"] == "User"


def utc(value):
    return datetime.strptime(value, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)


def unedited(comment):
    # REST timestamps alone cannot distinguish edits in the same second.
    query = """query($id: ID!) {
      node(id: $id) { ... on IssueComment { databaseId lastEditedAt isMinimized } }
    }"""
    node = json.loads(subprocess.check_output([
        "gh", "api", "graphql", "-f", "query=" + query, "-f", "id=" + comment["node_id"]
    ], text=True))["data"]["node"]
    require(node["databaseId"] == comment["id"] and node["lastEditedAt"] is None
            and node["isMinimized"] is False)


def owner_validation(pr, version, run, jobs):
    require(RID == 1306396623
            and run["workflow_id"] == 464187055
            and run["event"] == "pull_request" and run["path"] == ".github/workflows/pr-gate.yml")
    if pr["number"] in (OWNER_PR, 294):
        require(owner(pr["user"]))
    permission = api("collaborators/luckievan/permission")
    require(permission["permission"] == "admin" and owner(permission["user"]))
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    require(api(f"compare/{base}...{head}?per_page=1")["status"] == "ahead")
    # The reviewed base must already carry this exact policy, never a PR-only copy.
    for sha in (base, head):
        source = api("contents/tools/release/version_pr.py?ref=" + sha)
        require(base64.b64decode(source["content"]).decode() == Path(__file__).read_text(encoding="utf-8"))
    manifest = api("contents/sdk/version.json?ref=" + head)
    current = json.loads(base64.b64decode(manifest["content"]))
    require(current["version"] == version and current["buildNumber"] == 0)
    completed = utc(run["updated_at"])
    now = datetime.now(timezone.utc)
    require(completed <= now)
    if pr["number"] in (OWNER_PR, 294):
        require(now < completed + timedelta(hours=24))
    for name, label in (("release", "Validate version PR"), ("pr-gate", "Validate selected jobs")):
        job, = [j for j in jobs if j["name"] == name]
        step, = [s for s in job["steps"] if s["name"] == label]
        require(job["run_attempt"] == 1 and job["runner_id"] > 0 and job["status"] == "completed"
                and step["status"] == "completed" and step["conclusion"] == "success"
                and utc(step["completed_at"]) <= utc(job["completed_at"]) <= completed)
    return completed, now


def owner_confirmation(pr, version, merge, run, jobs, preview):
    require(version == OWNER_VERSION and pr["number"] == OWNER_PR)
    completed, now = owner_validation(pr, version, run, jobs)
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    message = (f"Axiom owner authorization: I personally confirm release v{version} "
               f"Mostorm-Labs/axiom@{RID} PR #{OWNER_PR} base={base} head={head} "
               f"merge={merge['sha']} tree={merge['tree']['sha']} run={run['id']} "
               f"attempt=1 success={run['updated_at']}")
    if preview:
        print(f"Verified release / Validate version PR and pr-gate / Validate selected jobs: "
              f"https://github.com/Mostorm-Labs/axiom/actions/runs/{run['id']}/attempts/1",
              file=sys.stderr)
        return message
    comments = api(f"issues/{OWNER_PR}/comments?per_page=100")
    require(len(comments) < 100)
    matches = [c for c in comments if c["body"] == message and owner(c["user"])]
    require(len(matches) == 1)
    comment = matches[0]
    created = utc(comment["created_at"])
    require(completed < created <= now and comment["updated_at"] == comment["created_at"]
            and comment["performed_via_github_app"] is None)
    if pr["merged"]:
        require(owner(pr["merged_by"]) and created < utc(pr["merged_at"]))
    unedited(comment)
    print(f"Owner authorization v{version} PR #{OWNER_PR} comment={comment['id']} "
          f"actor={OWNER_ID} created={comment['created_at']} run={run['id']}", file=sys.stderr)


# Owner decision e3719 applies only to the independently reviewed #294 tree.
REVIEWED_HEAD = "e8d1e192811997f21faf189b88af71752038e5ce"
REVIEWED_BASE = "023538ff1d80cc68e52c6387d6ba8fab46ec147b"
POLICY_FILES = {"tools/release/version_pr.py", "tools/release/tests/test_version_pr.py",
                "docs/sdk-version-pr.md"}


def authorized_sync(pr, version, run, jobs):
    require(version == "2.11.0" and pr["number"] == 294 and (not pr["merged"] or owner(pr["merged_by"])))
    owner_validation(pr, version, run, jobs)
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    policy = api("git/commits/" + base)
    sync = api("git/commits/" + head)
    require(len(policy["parents"]) == 2 and policy["parents"][0]["sha"] == REVIEWED_BASE
            and [p["sha"] for p in sync["parents"]] == [REVIEWED_HEAD, base])

    def files(ref):
        result = api(f"git/trees/{ref}?recursive=1")
        require(result["truncated"] is False)
        return {f["path"]: (f["mode"], f["sha"]) for f in result["tree"] if f["type"] != "tree"}

    # Only the reviewed main policy may differ from the already audited release.
    expected = files(REVIEWED_HEAD)
    approved = files(base)
    original = files(REVIEWED_BASE)
    for path in POLICY_FILES:
        require(approved[path][0] == "100644")
        original[path] = expected[path] = approved[path]
    require(original == approved and expected == files(head))
    print(f"Owner decision e3719 v2.11.0 PR #294 head={head} run={run['id']}", file=sys.stderr)


def maintainer(login):
    require(login == "luckievan")
    permission = api(f"collaborators/{login}/permission")
    user = permission["user"]
    require(permission["permission"] == "admin" and user["type"] == "User"
            and owner(user))
    return user


def rotation(version, before, after):
    require(version == "2.12.1")
    pattern = r"^      (AXIOM_XFER_" + version.replace(".", "") + r"_[0-9A-F]{32}):$"
    old, = re.findall(pattern, before[ROTATION[0]], re.M)
    new, = re.findall(pattern, after[ROTATION[0]], re.M)
    require(old != new and all(old in before[p] and new not in before[p]
                               and after[p] == before[p].replace(old, new) for p in ROTATION))


def files_at(sha):
    result = api(f"git/trees/{sha}?recursive=1")
    require(result["truncated"] is False)
    return {f["path"]: (f["mode"], f["sha"]) for f in result["tree"] if f["type"] != "tree"}


def contents(sha, path):
    return base64.b64decode(api(f"contents/{path}?ref={sha}")["content"]).decode()


def delta(before, after, paths):
    require(before.keys() == after.keys())
    require({p for p in before if before[p] != after[p]} == set(paths))
    require(all(before[p][0] == after[p][0] == "100644" for p in paths))


SOURCE = "831ef60a22c483bf6177a3e9cd77d21afee4027b"
PREVIOUS = "a7e007088627abb3500b6774fd73937380e29702"
ORIGINAL = "5f7b669af9076f7dbdc0e995f2ecae037f72fe5a"
TESTED = "2780f4ad8c894b466f7fa2e5b228bbc428ed177e"
TREE = "78e1cc83d8bf5c42437ba4575afb0ab4de8aba99"


def lineage(pr, number, sha, base, head, tested, checks):
    require(pr["number"] == number and (pr["merged"] and pr["merge_commit_sha"] == sha if sha else
            not pr["merged"] and pr["state"] == "open" and pr["merge_commit_sha"] == tested)
            and pr["base"]["sha"] == base and pr["head"]["sha"] == head
            and pr["base"]["repo"]["id"] == pr["head"]["repo"]["id"] == RID
            and pr["base"]["ref"] == "main" and owner(pr["user"]) and not pr["draft"])
    tree = api("git/commits/" + head)["tree"]["sha"]
    for ref in ((sha, tested) if sha else (tested,)):
        commit = api("git/commits/" + ref)
        require(commit["sha"] == ref and commit["verification"]["verified"]
                and [p["sha"] for p in commit["parents"]] == [base, head]
                and commit["tree"]["sha"] == tree)
    run, _ = validation(number, base, head, tested, checks)
    require(run["workflow_id"] == 464187055 and run["event"] == "pull_request"
            and run["path"] == ".github/workflows/pr-gate.yml"
            and (not sha or utc(run["updated_at"]) < utc(pr["merged_at"])))
    return pr, tree


def check_record(head, tested, tree, run, merged):
    # The protected environment attests the operator's comparison with the
    # independent review original. PR data never supplies that decision.
    if os.getenv("GITHUB_ACTIONS"):
        require(os.getenv("GITHUB_EVENT_NAME") == "push" and os.getenv("GITHUB_REF") == "refs/tags/v2.12.1"
                and os.getenv("GITHUB_REF_PROTECTED") == "true" and merged)
        raw = os.environ.get("CONTROL_315", "")
    else:
        from tools.release.trusted_pin import restricted
        env = "environments/axiom-release-2121"
        restricted(env, "v2.12.1")
        for scope in ("variables", "organization-variables"):
            page = api("actions/" + scope + "?per_page=100")
            require(page["total_count"] == len(page["variables"])
                    and not any(v["name"] == "AXIOM_CONTROL_315" for v in page["variables"]))
        item = api(env + "/variables/AXIOM_CONTROL_315")
        raw = item["value"]
        require(item["name"] == "AXIOM_CONTROL_315" and item["created_at"] == item["updated_at"])
        original = Path(os.environ["AXIOM_CONTROL_REVIEW_FILE"]).resolve(strict=True)
        require(not original.is_relative_to(Path(__file__).resolve().parents[2])
                and original.read_bytes() == raw.encode())
    record = json.loads(raw)
    task, stamp = record.get("review"), record.get("at")
    require(re.fullmatch("ctx_[a-f0-9]{12}", task or ""))
    expected = dict(repo=RID, version="2.12.1", source=SOURCE, pr=315, head=head, tested=tested,
                    tree=tree, checks=run["id"], attempt=1, decision="approved", review=task, at=stamp)
    require(raw == json.dumps(expected, sort_keys=True, separators=(",", ":")))
    require(isinstance(stamp, str) and utc(run["updated_at"]) <= utc(stamp) <= datetime.now(timezone.utc))
    if merged:
        require(utc(stamp) < utc(merged))
    if not os.getenv("GITHUB_ACTIONS"):
        require(utc(stamp) <= utc(item["created_at"]) and (not merged or utc(item["created_at"]) < utc(merged)))


def control_check(base=None):
    version = "2.12.1"
    require(RID == 1306396623)
    old, tree = lineage(api("pulls/312"), 312, SOURCE, PREVIOUS, ORIGINAL, TESTED, 52664409119)
    identity(old, version)
    actor = old["merged_by"]
    require(tree == TREE and not renewal(old) and actor["login"] == "Liar0320"
            and actor["id"] == 27603449 and actor["type"] == "User")
    reviews = api("pulls/312/reviews?per_page=100")
    require(len(reviews) < 100 and not independent(old, ORIGINAL, reviews))
    policy = api("pulls/315")
    control_head = policy["head"]["sha"]
    require(policy["head"]["ref"] == "luckievan/ci-115-reviewed-renewal")
    if base:
        require(owner(policy["merged_by"]) and utc(old["merged_at"]) < utc(policy["merged_at"]))
    else:
        maintainer("luckievan")
        require(policy["mergeable"] is True and api("branches/main")["commit"]["sha"] == SOURCE)
        require(subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip() == control_head
                and not subprocess.check_output(["git", "status", "--porcelain"]))
    runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + control_head + "&per_page=100")
    require(runs["total_count"] == 1)
    run, = runs["workflow_runs"]
    tested = run["display_title"].split()[4]
    require(re.fullmatch("[0-9a-f]{40}", tested))
    _, control_tree = lineage(policy, 315, base, SOURCE, control_head, tested, run["id"])
    reviews = api("pulls/315/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    delta(files_at(SOURCE), files_at(base or control_head), CONTROL)
    check_record(control_head, tested, control_tree, run, policy.get("merged_at"))
    return control_head


CONTROL_MERGE = "340440587b54c15fae6a0aafc1df28f914bdcc9c"
EXTENSION = {"tools/bootstrap_deps.py", "tools/release/version_pr.py", "tools/release/tests/test_version_pr.py",
             "docs/sdk-version-pr.md", ROTATION[0]}
ADDITIONS = {"tools/release/mosapi_preflight.py", "tools/release/tests/test_mosapi_preflight.py",
             ".github/workflows/mosapi-preflight.yml"}


ROUTE_HEAD = "0428cbf1ca08c324eb0661e1689d579cdbf564dd"
ROUTE_TESTED = "9237e6bdac5fa4e048341f99282cdac2fad87329"
ROUTE_MERGE = "88599a1173703cca279c5f8d936ab06a9dedd2e1"
ROUTE_RUN = 52703959742
ROUTE_TREE = "24d07928c402190c35f658890de93a6cdfbd9c1a"
DETAIL_HEAD = "3fad70faa9b89485977eee411c6d60f95eca0172"
DETAIL_TESTED = "6fbc7a5b9ea7dd2c951fe0bc825e148f13f511ea"
DETAIL_MERGE = "8a71044822bb5e9036ee5e718ba3a0c34f72fd6e"
DETAIL_TREE = "3d2d1dec6603a7e7fb2b95c9ccb8139c2fe0553d"
DETAIL_RUN = 52706803165
DECISION_HEAD = "e8a8890ab765db2bf1a4db7d1074a0482eead342"
DECISION_TESTED = "623d5df05a7e16c24847fedb0cfbde72c0c63300"
DECISION_MERGE = "ed977f78c0712be850c7ddbf480e59fbea8df104"
DECISION_TREE = "d8542bd27881be43db69a4fa0b45f0ce3d588295"
DECISION_RUN = 52710868712
CA_HEAD = "8d1e0cd2cb34e08e990ccac5c8dc25a969b438ef"
CA_TESTED = "7d9ab43faeef646acb8beb32686961443b47af1b"
CA_MERGE = "a9032efda4f9279c33a14bb1239fb5759ef18652"
CA_TREE = "269fa4efe8bb6e457fc1153fa5dc2c77273c9fad"
CA_RUN = 52715336688
CA_PLAN_DIGEST = "sha256:9c9e0ef72c76754e8f8ac133c664b63c8cab9f43c3df433c516c98235b5cda38"
CA_JOBS = {
    "classify": 163147423151, "ci": 163147522145, "pr-gate": 163155794531,
    "mac_bundle / Hosted Mac verification": 163147523790,
    "apple_adapter / required": 163155738118, "mac_host / required": 163155738475,
    "apple (ios-simulator-arm64) / required": 163155738705,
    "apple (ios-arm64) / required": 163155738728, "macos / required": 163155738732,
}
SCHED_HEAD = "6f71ec107758dbd32b7d583656a2e4771a35c0d1"
SCHED_TESTED = "a8e93d91c93dc18974df47d25334e64ea948c80c"
SCHED_MERGE = "5c979ef2f99981676d2ade991921cf554392c2fd"
SCHED_TREE = "b2b17c1d924a369e8857baaee971595976392ed0"
SCHED_RUN = 52734513558
ROTATION_HEAD = "c1c3fd923c42a68a608a3d6f9258529b382f2509"
ROTATION_TESTED = "e35abdb12554b8b78ca7ba9768cf1d105e8b2aa7"
ROTATION_MERGE = "3af6de0235247a0f81d4a5c9d1b8c1d1f7de1780"
ROTATION_TREE = "48c8667a7230a2a2ed92a379f1976ef102154284"
ROTATION_RUN = 52740527148
HOST_HEAD = "dd1799e2237ac77d7b446963be42db9942822f3e"
HOST_TESTED = "2d223817fc26abedd9ab0b57dedd1e8e5dff71b0"
HOST_MERGE = "ef3c7c5d79c0704c63ac22990eeb92d07e3b256b"
HOST_TREE = "81f5922f5fc7c6fa286753afd8abf0ea01679878"
HOST_RUN = 52742259677
NEW_PLANS = {
    322: (18233991469, "sha256:3871b09b51cfaa66dc680e9a039fe469c465fd2c4667bc2afb490e2e4e017023", {
        "android / Native android-arm64-v8a": 163212601387,
        "android / Native android-x86_64": 163212601227,
        "android_adapter / GT-G0-12 Android instrumentation (emulator)": 163216400769,
        "apple (ios-arm64) / required": 163231028212,
        "apple (ios-simulator-arm64) / required": 163231028240,
        "apple_adapter / required": 163231027729,
        "ci": 163212601014,
        "classify": 163212097559,
        "cli (windows-2025)": 163212600793,
        "core / conformance/pr-seed": 163214820537,
        "core / platform/pr-contract (android)": 163215159819,
        "core / platform/pr-contract (apple)": 163215159947,
        "core / platform/pr-contract (web)": 163215159895,
        "core / platform/pr-contract (windows)": 163215159835,
        "core / platform/pr-decision": 163215849873,
        "core / platform/protocol-seed": 163214820369,
        "core / verification/schema-validate": 163214507445,
        "headless / Hosted Mac verification": 163212602206,
        "infrastructure / sdk-infrastructure / ubuntu-24.04": 163217997426,
        "infrastructure / sdk-infrastructure / windows-2025": 163217997391,
        "infrastructure / semantic-consumer": 163217997524,
        "infrastructure / semantic-v2-validation / cross / android-arm64-v8a": 163218130314,
        "infrastructure / semantic-v2-validation / cross / android-x86_64": 163218130363,
        "infrastructure / semantic-v2-validation / cross / web-wasm32": 163218130401,
        "infrastructure / semantic-v2-validation / native / windows-x64-msvc-static": 163218130253,
        "infrastructure / semantic-v2-validation / preflight": 163217997646,
        "infrastructure / semantic-v2-validation / result": 163222065179,
        "infrastructure / skia-historical-consumer": 163217997506,
        "live": 163212600588,
        "macos / required": 163231028158,
        "mcp": 163216617681,
        "plugin": 163212600880,
        "pr-gate": 163231097544,
        "protocol_package": 163212600807,
        "release_contract / contracts (ubuntu-24.04)": 163212601071,
        "release_contract / contracts (windows-2025)": 163212601134,
        "sdk / SDK web": 163212601325,
        "semantic / semantic-codec / hosted-linux": 163212601368,
        "skill": 163212600516,
        "target_linux": 163212600755,
        "windows_adapter / GT-G0-11 Win32/D3D12 WARP": 163212601813,
        "windows_native / windows-native": 163212601190
    }),
    324: (18236716233, "sha256:c083e5ec84b777adcdc3a0522c9300b4a671828167fe35e9828577b3308c111b", {
        "ci": 163232479141,
        "classify": 163232338841,
        "pr-gate": 163233007112
    }),
    325: (18237381373, "sha256:11f38648803fd6b8b2c66823b180bc50217efb6fe3294c10bc800aa6dc57375e", {
        "ci": 163238987382, "classify": 163238169920, "pr-gate": 163239526137
    }),
}
SYNC = "0f686e192d11c56e9d00114ae24483b811587dea"
OLD_HEAD = "8f3b208f2620ea0492214a8efcf57cfd108b9cce"
OLD_TREE = "eeac789caceb3b56b865f8269d47b96f84ee5ead"
SYNC_TREE = "ebfee1ab6150483cd3bbf2a44b553f153df435e1"


def sync_topology(tip, read):
    require(read(tip)[0] == [SYNC] and read(SYNC) == ([OLD_HEAD, HOST_MERGE], SYNC_TREE)
            and read(OLD_HEAD) == (["b4615ad6f5db04062c863266133f446ebf75d0b3"], OLD_TREE))


PERF_HEAD = "504166a3022a3a508a41719e8723f31143eccc88"
PERF_TESTED = "8a5fe6b7a41ebee156c9e1500374598373c512df"
PERF_MERGE = "81401418b533ae289ac5d5fc2857c1954ee99840"
PERF_TREE = "3214e4074bed3554f43b713d07aa899aa8cda819"


def product_source():
    # #323 is an explicitly selected product input, not successful CI evidence.
    # Its first verification lost the live PR refs after merge. Pin that fact;
    # the subsequent full checks must validate the resulting product afresh.
    pr = api("pulls/323")
    require(pr["number"] == 323 and pr["merged"] and pr["merge_commit_sha"] == PERF_MERGE
            and owner(pr["merged_by"]) and owner(pr["user"]) and not pr["draft"]
            and pr["base"]["repo"]["id"] == pr["head"]["repo"]["id"] == RID
            and pr["base"]["ref"] == "main" and pr["base"]["sha"] == CA_MERGE
            and pr["head"]["ref"] == "luckievan/axiom-web-fullscreen"
            and pr["head"]["sha"] == PERF_HEAD and pr["changed_files"] == 64)
    require(api("git/commits/" + PERF_HEAD)["tree"]["sha"] == PERF_TREE)
    for ref in (PERF_TESTED, PERF_MERGE):
        commit = api("git/commits/" + ref)
        require(commit["sha"] == ref and commit["verification"]["verified"]
                and [p["sha"] for p in commit["parents"]] == [CA_MERGE, PERF_HEAD]
                and commit["tree"]["sha"] == PERF_TREE)
    reviews = api("pulls/323/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    for checks, sequence, kind in ((52730875175, 357, "verify"), (52730897578, 358, "metadata")):
        run = api(f"actions/runs/{checks}/attempts/1")
        require(run["id"] == checks and run["run_number"] == sequence and run["run_attempt"] == 1
                and run["repository"]["id"] == run["head_repository"]["id"] == RID
                and run["workflow_id"] == 464187055 and run["path"] == ".github/workflows/pr-gate.yml"
                and run["event"] == "pull_request" and run["head_sha"] == PERF_HEAD
                and run["display_title"] == f"{kind} #323 main {CA_MERGE} {PERF_TESTED} 64 hosted"
                and run["status"] == "completed" and run["conclusion"] == "failure"
                and utc(run["created_at"]) < utc(pr["merged_at"]) < utc(run["updated_at"]))


def route_source():
    pr = api("pulls/318")
    require(owner(pr["merged_by"]) and pr["head"]["ref"] == "fix-apple-request" and pr["changed_files"] == 3)
    _, tree = lineage(pr, 318, ROUTE_MERGE, CONTROL_MERGE, ROUTE_HEAD, ROUTE_TESTED, ROUTE_RUN)
    require(tree == ROUTE_TREE)
    reviews = api("pulls/318/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    delta(files_at(CONTROL_MERGE), files_at(ROUTE_MERGE),
          {".github/workflows/pr-apple-controller.yml", ".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"})
    pr = api("pulls/319")
    require(owner(pr["merged_by"]) and pr["head"]["ref"] == "fix-apple-pr-contract" and pr["changed_files"] == 2)
    _, tree = lineage(pr, 319, DETAIL_MERGE, ROUTE_MERGE, DETAIL_HEAD, DETAIL_TESTED, DETAIL_RUN)
    require(tree == DETAIL_TREE)
    reviews = api("pulls/319/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    delta(files_at(ROUTE_MERGE), files_at(DETAIL_MERGE),
          {".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"})
    pr = api("pulls/320")
    require(owner(pr["merged_by"]) and pr["head"]["ref"] == "fix-apple-decision" and pr["changed_files"] == 2)
    _, tree = lineage(pr, 320, DECISION_MERGE, DETAIL_MERGE, DECISION_HEAD, DECISION_TESTED, DECISION_RUN)
    require(tree == DECISION_TREE)
    reviews = api("pulls/320/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    delta(files_at(DETAIL_MERGE), files_at(DECISION_MERGE),
          {".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"})
    pr = api("pulls/321")
    require(owner(pr["merged_by"]) and pr["head"]["ref"] == "fix-apple-worker-ca" and pr["changed_files"] == 2)
    _, tree = lineage(pr, 321, CA_MERGE, DECISION_MERGE, CA_HEAD, CA_TESTED, CA_RUN)
    require(tree == CA_TREE)
    reviews = api("pulls/321/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    delta(files_at(DECISION_MERGE), files_at(CA_MERGE),
          {".github/workflows/pr-apple-local.yml", "tools/ci/test_pr_apple.py"})
    product_source()
    for number, branch, prior, tip, tested, result, expected, checks, paths in (
            (322, "fix-reviewed-node-groups", PERF_MERGE, SCHED_HEAD, SCHED_TESTED, SCHED_MERGE,
             SCHED_TREE, SCHED_RUN, {"tools/ci/mac_schedule.py", "tools/ci/test_mac_schedule.py"}),
            (324, "fix-apple-rotation", SCHED_MERGE, ROTATION_HEAD, ROTATION_TESTED, ROTATION_MERGE,
             ROTATION_TREE, ROTATION_RUN, {".github/routing/pr_apple.py", "tools/ci/test_pr_apple.py"}),
            (325, "fix-rotation-apple-host", ROTATION_MERGE, HOST_HEAD, HOST_TESTED, HOST_MERGE,
             HOST_TREE, HOST_RUN, {"tools/ci/impact.py", "tools/ci/test_impact.py"})):
        pr = api(f"pulls/{number}")
        require(owner(pr["merged_by"]) and pr["head"]["ref"] == branch and pr["changed_files"] == 2)
        _, tree = lineage(pr, number, result, prior, tip, tested, checks)
        require(tree == expected)
        reviews = api(f"pulls/{number}/reviews?per_page=100")
        require(len(reviews) < 100)
        no_objections(reviews)
        delta(files_at(prior), files_at(result), paths)


def apple_admission(pr, head, variables):
    # Before synchronize GitHub still exposes the previous base, with a
    # conflicted merge ref. The live refs are verified separately below.
    require(pr["number"] == 317 and pr["state"] == "open" and not pr["draft"] and owner(pr["user"])
            and pr["base"]["repo"]["id"] == pr["head"]["repo"]["id"] == RID
            and pr["base"]["ref"] == "main" and pr["base"]["sha"] == CA_MERGE
            and pr["head"]["ref"] == "ci-126-mosapi-readonly" and pr["head"]["sha"] == OLD_HEAD != head
            and "merge_commit_sha" in pr and pr["merge_commit_sha"] is None and pr["mergeable"] is False
            and pr["mergeable_state"] == "dirty" and pr["changed_files"] == 10)
    require(variables.get("AXIOM_APPLE_POOL") == "reviewed-existing-v1"
            and variables.get("AXIOM_PR_MAC_POLICY") == "03"
            and variables.get("AXIOM_APPLE_REVIEW") == HOST_MERGE + ":" + head)


def apple_check():
    """Read-only last check before the synchronize event snapshots PR routing."""
    from tools.release.trusted_pin import git
    head = git("rev-parse", "HEAD").decode().strip()
    require(not git("status", "--porcelain") and git("branch", "--show-current").strip() == b"ci-126-mosapi-readonly")
    require(owner(json.loads(subprocess.check_output(["gh", "api", "user"]))))
    maintainer("luckievan")
    control_check(CONTROL_MERGE)
    route_source()
    require(api("branches/main")["commit"]["sha"] == HOST_MERGE)
    pr = api("pulls/317")
    require(pr["head"]["sha"] == OLD_HEAD)
    sync_topology(head, lambda ref: (git("show", "-s", "--format=%P", ref).decode().split(),
                                     git("rev-parse", ref + "^{tree}").decode().strip()))
    require(set(git("diff", "--name-only", HOST_MERGE, head).decode().splitlines()) == EXTENSION | ADDITIONS)
    require(api("actions/workflows/pr-gate.yml/runs?head_sha=" + head)["total_count"] == 0)
    names = ("AXIOM_APPLE_POOL", "AXIOM_PR_MAC_POLICY", "AXIOM_APPLE_REVIEW")
    apple_admission(pr, head, {name: api("actions/variables/" + name)["value"] for name in names})
    require(api("git/ref/heads/ci-126-mosapi-readonly")["object"]["sha"] == OLD_HEAD
            and api("git/ref/heads/main")["object"]["sha"] == HOST_MERGE)
    print(HOST_MERGE + ":" + head)


def apple_receipt(parent, tested, base):
    path = "actions/workflows/pr-apple-local.yml/runs?event=workflow_dispatch&head_sha=" + base
    page = api(path + "&per_page=100")
    require(page["total_count"] == len(page["workflow_runs"]))
    title = f"Apple worker {parent} bundle {tested}"
    child, = [r for r in page["workflow_runs"] if r["display_title"] == title]
    require(child["repository"]["id"] == child["head_repository"]["id"] == RID
            and child["head_sha"] == base and child["head_branch"] == "main"
            and child["actor"]["login"] == child["triggering_actor"]["login"] == "github-actions[bot]"
            and child["run_attempt"] == 1 and child["conclusion"] == "success")
    jobs = api(f"actions/runs/{child['id']}/attempts/1/jobs?per_page=100")
    job, = jobs["jobs"]
    require(jobs["total_count"] == 1 and job["run_id"] == child["id"] and job["run_attempt"] == 1
            and job["name"] == "local bundle" and job["head_sha"] == base
            and job["conclusion"] == "success" and job["runner_id"] == 666
            and job["runner_group_id"] == 1 and job["runner_group_name"] == "default"
            and job["runner_name"] == "mac-ci-arm64-03-Gin"
            and set(job["labels"]) == {"self-hosted", "macOS", "ARM64", "mac-ci-arm64-03"})


def verify_extension(base):
    route_source()
    # Resolve the signed control merge from GitHub, never from candidate input.
    link, = api(f"commits/{base}/pulls")
    require(RID == 1306396623 and link["number"] == 317)
    number = 317
    maintainer("luckievan")
    pr = api(f"pulls/{number}")
    require(pr["head"]["ref"] == "ci-126-mosapi-readonly" and owner(pr["merged_by"]))
    tip = pr["head"]["sha"]

    def remote(ref):
        obj = api("git/commits/" + ref)
        require(obj["sha"] == ref)
        return [p["sha"] for p in obj["parents"]], obj["tree"]["sha"]

    sync_topology(tip, remote)
    runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + tip + "&per_page=100")
    require(runs["total_count"] == 1)
    run, = runs["workflow_runs"]
    tested = run["display_title"].split()[4]
    require(re.fullmatch("[0-9a-f]{40}", tested))
    require(run["display_title"].endswith(" 8 review"))
    lineage(pr, number, base, HOST_MERGE, tip, tested, run["id"])
    apple_receipt(run["id"], tested, HOST_MERGE)
    reviews = api(f"pulls/{number}/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    before, after = files_at(HOST_MERGE), files_at(base)
    require(after.keys() - before.keys() == ADDITIONS)
    require(all(after[path][0] == "100644" for path in ADDITIONS))
    delta(before, {p: v for p, v in after.items() if p not in ADDITIONS}, EXTENSION)


def original_source(base, head, version):
    require(version == "2.12.1")
    control_head = control_check(CONTROL_MERGE)
    verify_extension(base)
    previous, source = PREVIOUS, SOURCE
    prior = json.loads(contents(previous, "sdk/version.json"))["version"]
    current = json.loads(contents(source, "sdk/version.json"))
    require(current["version"] == version and current["buildNumber"] == 0
            and tuple(map(int, prior.split("."))) < tuple(map(int, version.split("."))))
    control = files_at(base)
    delta(control, files_at(head), ROTATION)
    rotation(version, *({p: contents(sha, p) for p in ROTATION} for sha in (base, head)))
    return f" source={SOURCE} original={ORIGINAL} tested={TESTED} checks=52664409119 control={control_head}"


def authorize(pr, version, merge, checks, mode=None, merger=None):
    number = pr["number"]
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    reviews = api(f"pulls/{number}/reviews?per_page=100")
    require(len(reviews) < 100)
    no_objections(reviews)
    run, jobs = validation(number, base, head, merge["sha"], checks)
    if number == 294 and version == "2.11.0":
        require(mode is None)
        return authorized_sync(pr, version, run, jobs)
    if number == OWNER_PR and version == OWNER_VERSION:
        if mode or not independent(pr, head, reviews):
            return owner_confirmation(pr, version, merge, run, jobs, mode == "owner-text")
        return
    require(merger is not None and owner(merger))
    if not renewal(pr):
        prior = json.loads(contents(base, "sdk/version.json"))["version"]
        require(tuple(map(int, prior.split("."))) < tuple(map(int, version.split("."))))
    if pr["merged"]:
        require(utc(run["updated_at"]) < utc(pr["merged_at"]))
    require(merge["verification"]["verified"] and run["event"] == "pull_request")
    require(merge["tree"]["sha"] == api("git/commits/" + head)["tree"]["sha"])
    # Review and merge eligibility grant no publication authority. The trusted
    # operator must separately authorize this exact tag and sign its receipt.
    owner_validation(pr, version, run, jobs)
    source = ""
    if renewal(pr):
        source = original_source(base, head, version)
        require(run["display_title"] == f"verify #{number} main {base} {merge['sha']} 3 review")
        apple_receipt(run["id"], merge["sha"], base)
    print(f"Verified PR #{number} head={head} tested={merge['sha']} run={run['id']} "
          f"maintainer={merger['login']}/{merger['id']}{source}", file=sys.stderr)


def unpublished(version):
    tag = "v" + version
    for kind in ("tags", "heads"):
        require(not api(f"git/matching-refs/{kind}/{tag}"))
    releases = api("releases?per_page=100")
    require(len(releases) < 100 and not any(r["draft"] or r["tag_name"] == tag for r in releases))
    require(api("actions/runs?branch=" + tag)["total_count"] == 0)


def before_merge(mode, number=None, login=None):
    merger = None
    if mode == "review-check":
        require(type(number) is int and number > 0 and number not in (294, OWNER_PR))
        merger = maintainer(login)
        version = api(f"pulls/{number}")["title"].removeprefix("Axiom SDK v")
        require(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version))
    else:
        require(mode in ("owner-text", "owner-check", "check-294"))
        number, version = (294, "2.11.0") if mode == "check-294" else (OWNER_PR, OWNER_VERSION)
    pr = api(f"pulls/{number}")
    require(pr["number"] == number)
    identity(pr, version)
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    require(pr["state"] == "open" and not pr["merged"] and pr["mergeable"] is True
            and api("branches/main")["commit"]["sha"] == base)
    merge = api("git/commits/" + pr["merge_commit_sha"])
    require(merge["sha"] == pr["merge_commit_sha"] and [p["sha"] for p in merge["parents"]] == [base, head])
    if merger:
        require(pr["mergeable_state"] == "clean")
        unpublished(version)
    return authorize(pr, version, merge, None, None if mode == "check-294" else mode, merger)


def merged_candidate(sha, tested, checks, version):
    require(re.fullmatch("[0-9a-f]{40}", sha) and re.fullmatch("[0-9a-f]{40}", tested)
            and type(checks) is int and checks > 0)
    commit = api("git/commits/" + sha)
    base, head = [p["sha"] for p in commit["parents"]]
    merge = api("git/commits/" + tested)
    require(sha == commit["sha"] == api("branches/main")["commit"]["sha"]
            and merge["sha"] == tested and [p["sha"] for p in merge["parents"]] == [base, head]
            and merge["tree"]["sha"] == commit["tree"]["sha"])
    pr, = api(f"commits/{sha}/pulls")
    number = pr["number"]
    pr = api(f"pulls/{number}")
    identity(pr, version)
    require(pr["merged"] and pr["merge_commit_sha"] == sha and pr["head"]["sha"] == head
            and pr["base"]["sha"] == base and commit["verification"]["verified"])
    actor = pr["merged_by"]
    require(owner(actor) and maintainer(actor["login"])["id"] == actor["id"])
    return base, pr, merge


def delivery_idle():
    # The journal creates this deployment before any media POST. No status
    # (even failure) authorizes starting over with the same release.
    require(not api("deployments?environment=sdk-mosapi-v2.12.1&per_page=1"))
    first = "actions/workflows/sdk-mosapi.yml/runs?per_page=100"
    deliveries = api(first)
    total = deliveries["total_count"]
    require(0 <= total <= 1000)
    seen = set()
    for page in range(1, (total + 99) // 100 + 1):
        if page > 1:
            deliveries = api(first + "&page=" + str(page))
        require(deliveries["total_count"] == total)
        for run in deliveries["workflow_runs"]:
            # workflow_run and manual recovery both execute on main. Without
            # a proven tag, an active writer may belong to this version.
            require(run["status"] == "completed" and run["id"] not in seen)
            seen.add(run["id"])
    require(len(seen) == total)


def require_cms_check(sha, merged_at, issued=None):
    if issued is None:
        delivery_idle()
    path = "actions/workflows/mosapi-preflight.yml/runs?head_sha=" + sha + "&per_page=100"
    page = api(path)
    require(0 < page["total_count"] == len(page["workflow_runs"]))
    run = max(page["workflow_runs"], key=lambda entry: entry["run_number"])
    require(run["path"] == ".github/workflows/mosapi-preflight.yml"
            and run["event"] == "workflow_dispatch" and run["head_branch"] == "main"
            and run["repository"]["id"] == run["head_repository"]["id"] == RID
            and run["head_sha"] == sha and run["run_attempt"] == 1
            and owner(run["actor"]) and owner(run["triggering_actor"])
            and run["status"] == "completed" and run["conclusion"] == "success"
            and utc(merged_at) <= utc(run["created_at"]) <= utc(run["updated_at"])
            <= datetime.now(timezone.utc))
    # Reconstruct the same window at tag verification using signed time.
    reference = datetime.now(timezone.utc) if issued is None else datetime.fromtimestamp(issued, timezone.utc)
    require(utc(run["updated_at"]) <= reference <= utc(run["created_at"]) + timedelta(seconds=TTL))
    jobs = api(f"actions/runs/{run['id']}/attempts/1/jobs?per_page=100")
    job, = jobs["jobs"]
    require(jobs["total_count"] == 1 and job["run_id"] == run["id"] and job["run_attempt"] == 1
            and job["head_sha"] == sha and job["name"] == "inspect" and job["conclusion"] == "success")
    for label in ("Verify signed main control merge and its tested source",
                  "Collect counts only and stop for reconciliation", "Recheck delivery journal and writers"):
        step, = [s for s in job["steps"] if s["name"] == label]
        require(step["conclusion"] == "success")


def query_source(sha):
    require(api("branches/main")["commit"]["sha"] == sha)
    link, = api(f"commits/{sha}/pulls")
    if link["number"] == 317:
        verify_extension(sha)
    else:
        pr = api(f"pulls/{link['number']}")
        identity(pr, "2.12.1")
        require(renewal(pr) and owner(pr["merged_by"]))
        base, head = pr["base"]["sha"], pr["head"]["sha"]
        verify_extension(base)
        runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + head + "&per_page=100")
        run, = runs["workflow_runs"]
        tested = run["display_title"].split()[4]
        require(re.fullmatch("[0-9a-f]{40}", tested))
        lineage(pr, link["number"], sha, base, head, tested, run["id"])
        require(runs["total_count"] == 1 and run["display_title"].endswith(" 3 review"))
        apple_receipt(run["id"], tested, base)
        reviews = api(f"pulls/{link['number']}/reviews?per_page=100")
        require(len(reviews) < 100)
        no_objections(reviews)
        delta(files_at(base), files_at(head), ROTATION)
        rotation("2.12.1", *({p: contents(ref, p) for p in ROTATION} for ref in (base, head)))
    require(api("branches/main")["commit"]["sha"] == sha)


def evidence(sha, tested, checks, version, issued=None):
    base, pr, merge = merged_candidate(sha, tested, checks, version)
    authorize(pr, version, merge, checks, merger=pr["merged_by"])
    if renewal(pr):
        require_cms_check(sha, pr["merged_at"], issued)
    return base, pr


def trusted(sha, tested, checks, issued=None):
    base, pr = evidence(sha, tested, checks, registry.coordinates()[registry.WEB], issued)
    previous = api("contents/sdk/version.json?ref=" + base)
    candidate(json.loads(base64.b64decode(previous["content"])), json.loads(Path("sdk/version.json").read_text()), pr)


if __name__ == "__main__":
    if sys.argv[1:] == ["apple-check"]:
        apple_check()
    elif sys.argv[1:] == ["extension-check"]:
        sha = os.environ["GITHUB_SHA"]
        query_source(sha)
        delivery_idle()
    elif sys.argv[1:] == ["delivery-check"]:
        delivery_idle()
        require(api("branches/main")["commit"]["sha"] == os.environ["GITHUB_SHA"])
    elif sys.argv[1:] == ["control-check"]:
        print(control_check())
    elif len(sys.argv) == 4 and sys.argv[1] == "review-check":
        before_merge(sys.argv[1], int(sys.argv[2]), sys.argv[3])
    elif sys.argv[1:] == ["preflight"]:
        preflight()
    elif sys.argv[1:] == ["owner-text"]:
        print(before_merge("owner-text"))
    elif sys.argv[1:] == ["owner-check"]:
        before_merge("owner-check")
    elif sys.argv[1:] == ["check-294"]:
        before_merge("check-294")
    elif sys.argv[1:] == ["verify"]:
        # Called only after registry_receipt independently verified this exact signed tag.
        ref = api("git/ref/tags/" + os.environ["GITHUB_REF_NAME"])["object"]
        tag = api("git/tags/" + ref["sha"])
        require(tag["object"]["sha"] == os.environ["GITHUB_SHA"])
        doc = json.loads(base64.b64decode(tag["message"].split(".")[1], validate=True))
        trusted(os.environ["GITHUB_SHA"], doc["tested"], doc["checks"], doc["issued"])
    else:
        sys.exit("Expected preflight, review-check PR LOGIN, owner-text, owner-check, check-294 or verify")
