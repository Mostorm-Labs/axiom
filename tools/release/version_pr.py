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
from tools.release.registry_receipt import RID, api


def require(ok):
    if not ok:
        raise ValueError("Invalid version PR evidence")


def identity(pr, version):
    require(pr["base"]["ref"] == "main" and pr["head"]["ref"] == "release/v" + version
            and pr["title"] == "Axiom SDK v" + version
            and pr["base"]["repo"]["id"] == pr["head"]["repo"]["id"] == RID
            and pr["draft"] is False)


def candidate(base, current, pr):
    from tools.ci.version_scope import validate_checkout
    validate_checkout()
    version = current["version"]
    require(tuple(map(int, version.split("."))) > tuple(map(int, base["version"].split(".")))
            and current["buildNumber"] == 0)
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
    if previous["version"] != current["version"] or pr["head"]["ref"].startswith("release/v"):
        candidate(previous, current, pr)
        from tools.release.continuation import check_workflows
        check_workflows(base, parents[0], 'v' + current['version'])


def independent(pr, head, reviews):
    decisions = {}
    for review in sorted(reviews, key=lambda r: r["id"]):
        if review["state"] != "COMMENTED":
            decisions[review["user"]["id"]] = review
    require(not any(r["state"] == "CHANGES_REQUESTED" for r in decisions.values()))
    return any(r["state"] == "APPROVED" and r["commit_id"] == head
                and r["author_association"] in ("OWNER", "MEMBER", "COLLABORATOR")
                and r["user"]["type"] == "User" and uid != pr["user"]["id"]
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
            and owner(pr["user"]) and run["workflow_id"] == 464187055
            and run["event"] == "pull_request" and run["path"] == ".github/workflows/pr-gate.yml")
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
    require(completed <= now < completed + timedelta(hours=24))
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


def authorize(pr, version, merge, checks, mode=None):
    number = pr["number"]
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    reviews = api(f"pulls/{number}/reviews?per_page=100")
    require(len(reviews) < 100)
    reviewed = independent(pr, head, reviews)
    run, jobs = validation(number, base, head, merge["sha"], checks)
    if number == 294 and version == "2.11.0":
        require(mode is None)
        return authorized_sync(pr, version, run, jobs)
    if mode or not reviewed:
        return owner_confirmation(pr, version, merge, run, jobs, mode == "owner-text")


def before_merge(mode):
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
    return authorize(pr, version, merge, None, None if mode == "check-294" else mode)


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
            and pr["base"]["sha"] == base and pr["merged_by"]["login"] == "luckievan")
    return base, pr, merge


def evidence(sha, tested, checks, version):
    base, pr, merge = merged_candidate(sha, tested, checks, version)
    authorize(pr, version, merge, checks)
    return base, pr


def trusted(sha, tested, checks):
    base, pr = evidence(sha, tested, checks, registry.coordinates()[registry.WEB])
    previous = api("contents/sdk/version.json?ref=" + base)
    candidate(json.loads(base64.b64decode(previous["content"])), json.loads(Path("sdk/version.json").read_text()), pr)


if __name__ == "__main__":
    if sys.argv[1:] == ["preflight"]:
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
        trusted(os.environ["GITHUB_SHA"], doc["tested"], doc["checks"])
    else:
        sys.exit("Expected preflight, owner-text, owner-check, check-294 or verify")
