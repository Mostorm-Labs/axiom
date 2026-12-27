"""Read-only checks shared by the version PR, trusted operator and tag verifier."""
import base64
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


def approved(pr, head, reviews):
    decisions = {}
    for review in sorted(reviews, key=lambda r: r["id"]):
        if review["state"] != "COMMENTED":
            decisions[review["user"]["id"]] = review
    require(any(r["state"] == "APPROVED" and r["commit_id"] == head
                and r["author_association"] in ("OWNER", "MEMBER", "COLLABORATOR")
                and r["user"]["type"] == "User" and uid != pr["user"]["id"]
                for uid, r in decisions.items())
            and not any(r["state"] == "CHANGES_REQUESTED" for r in decisions.values()))


def evidence(sha, tested, checks, version):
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
    reviews = api(f"pulls/{number}/reviews?per_page=100")
    require(len(reviews) < 100)
    approved(pr, head, reviews)
    runs = api("actions/workflows/pr-gate.yml/runs?event=pull_request&head_sha=" + head + "&per_page=100")
    require(runs["total_count"] == len(runs["workflow_runs"]))
    run = max(runs["workflow_runs"], key=lambda r: r["run_number"])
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
    return base, pr


def trusted(sha, tested, checks):
    base, pr = evidence(sha, tested, checks, registry.coordinates()[registry.WEB])
    previous = api("contents/sdk/version.json?ref=" + base)
    candidate(json.loads(base64.b64decode(previous["content"])), json.loads(Path("sdk/version.json").read_text()), pr)


if __name__ == "__main__":
    if sys.argv[1:] == ["preflight"]:
        preflight()
    elif sys.argv[1:] == ["verify"]:
        # Called only after registry_receipt independently verified this exact signed tag.
        ref = api("git/ref/tags/" + os.environ["GITHUB_REF_NAME"])["object"]
        tag = api("git/tags/" + ref["sha"])
        require(tag["object"]["sha"] == os.environ["GITHUB_SHA"])
        doc = json.loads(base64.b64decode(tag["message"].split(".")[1], validate=True))
        trusted(os.environ["GITHUB_SHA"], doc["tested"], doc["checks"])
    else:
        sys.exit("Expected preflight or verify")
