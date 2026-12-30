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


ROTATION = (".github/workflows/sdk-execute.yml", ".github/workflows/sdk-preview-release.yml",
            "tools/release/tests/release-entry.test.cjs")
CONTROL = {"tools/release/version_pr.py", "tools/release/continuation.py", "tools/release/trusted_pin.py",
           "tools/release/tests/test_version_pr.py", "tools/ci/classify.py", "docs/sdk-version-pr.md"}


def renewal(pr):
    return pr["head"]["ref"].startswith("release-review/v")


def identity(pr, version):
    prefix = "release-review/v" if renewal(pr) else "release/v"
    require(pr["base"]["ref"] == "main" and pr["head"]["ref"] == prefix + version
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


def independent(pr, head, reviews):
    decisions = {}
    for review in sorted(reviews, key=lambda r: r["id"]):
        if review["state"] != "COMMENTED":
            decisions[review["user"]["id"]] = review
    require(not any(r["state"] == "CHANGES_REQUESTED" for r in decisions.values()))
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
    require(re.fullmatch("[A-Za-z0-9-]+", login))
    permission = api(f"collaborators/{login}/permission")
    user = permission["user"]
    require(permission["permission"] == "admin" and user["type"] == "User"
            and user["login"] == login and type(user["id"]) is int and user["id"] > 0)
    return user


def rotation(version, before, after):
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


def original_source(base, head, version):
    # Only a signed control merge directly above the signed original version.
    policy = api("git/commits/" + base)
    source, _ = [p["sha"] for p in policy["parents"]]
    commit = api("git/commits/" + source)
    require(policy["verification"]["verified"] and commit["verification"]["verified"]
            and policy["sha"] == base and commit["sha"] == source)
    previous, original = [p["sha"] for p in commit["parents"]]
    old, = api(f"commits/{source}/pulls")
    old = api(f"pulls/{old['number']}")
    identity(old, version)
    require(not renewal(old) and old["merged"] and old["merge_commit_sha"] == source
            and old["base"]["sha"] == previous and old["head"]["sha"] == original)
    old_reviews = api(f"pulls/{old['number']}/reviews?per_page=100")
    require(len(old_reviews) < 100)
    independent(old, original, old_reviews)  # Objections block. No approval is carried forward.
    prior = json.loads(contents(previous, "sdk/version.json"))["version"]
    current = json.loads(contents(source, "sdk/version.json"))
    require(current["version"] == version and current["buildNumber"] == 0
            and tuple(map(int, prior.split("."))) < tuple(map(int, version.split("."))))
    control = files_at(base)
    delta(files_at(source), control, CONTROL)
    delta(control, files_at(head), ROTATION)
    rotation(version, *({p: contents(sha, p) for p in ROTATION} for sha in (base, head)))
    runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + original + "&per_page=100")
    require(0 < runs["total_count"] == len(runs["workflow_runs"]))
    run = max(runs["workflow_runs"], key=lambda r: r["run_number"])
    tested = run["display_title"].split()[4]
    require(re.fullmatch("[0-9a-f]{40}", tested))
    synthetic = api("git/commits/" + tested)
    require(synthetic["sha"] == tested and synthetic["verification"]["verified"]
            and [p["sha"] for p in synthetic["parents"]] == [previous, original]
            and synthetic["tree"]["sha"] == commit["tree"]["sha"])
    validation(old["number"], previous, original, tested, run["id"])
    return f" source={source} original={original} tested={tested} checks={run['id']}"


def authorize(pr, version, merge, checks, mode=None, merger=None):
    number = pr["number"]
    base, head = pr["base"]["sha"], pr["head"]["sha"]
    reviews = api(f"pulls/{number}/reviews?per_page=100")
    require(len(reviews) < 100)
    reviewed = independent(pr, head, reviews)
    run, jobs = validation(number, base, head, merge["sha"], checks)
    if number == 294 and version == "2.11.0":
        require(mode is None)
        return authorized_sync(pr, version, run, jobs)
    if number == OWNER_PR and version == OWNER_VERSION:
        if mode or not reviewed:
            return owner_confirmation(pr, version, merge, run, jobs, mode == "owner-text")
        return
    require(reviewed and merger is not None)
    if pr["merged"]:
        require(utc(run["updated_at"]) < utc(pr["merged_at"]))
    require(merge["verification"]["verified"] and run["event"] == "pull_request")
    require(merge["tree"]["sha"] == api("git/commits/" + head)["tree"]["sha"])
    # Review and merge eligibility grant no publication authority. The trusted
    # operator must separately authorize this exact tag and sign its receipt.
    owner_validation(pr, version, run, jobs)
    source = original_source(base, head, version) if renewal(pr) else ""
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
        unpublished(version)
        registry_version = json.loads(contents(base, "sdk/version.json"))["version"]
        if renewal(pr):
            require(version == registry_version)
        else:
            require(tuple(map(int, version.split("."))) > tuple(map(int, registry_version.split("."))))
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
    if number in (294, OWNER_PR):
        require(owner(actor))
    require(actor["type"] == "User" and maintainer(actor["login"])["id"] == actor["id"])
    return base, pr, merge


def evidence(sha, tested, checks, version):
    base, pr, merge = merged_candidate(sha, tested, checks, version)
    authorize(pr, version, merge, checks, merger=pr["merged_by"])
    return base, pr


def trusted(sha, tested, checks):
    base, pr = evidence(sha, tested, checks, registry.coordinates()[registry.WEB])
    previous = api("contents/sdk/version.json?ref=" + base)
    candidate(json.loads(base64.b64decode(previous["content"])), json.loads(Path("sdk/version.json").read_text()), pr)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "review-check":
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
        trusted(os.environ["GITHUB_SHA"], doc["tested"], doc["checks"])
    else:
        sys.exit("Expected preflight, review-check PR LOGIN, owner-text, owner-check, check-294 or verify")
