"""Run only from the separately reviewed control checkout, never a PR job."""
import argparse
import hashlib
import json
import os
import re
import subprocess
import shutil
import sys
import tempfile
from pathlib import Path

REPO = "Mostorm-Labs/axiom"
KEY = "AXIOM_REGISTRY_TOOL_SHA256"
FILES = ("registry_receipt.py", "registry_preflight.py", "registry_reader.cjs")


def require(ok):
    if not ok:
        raise ValueError("Unverified release authority or registry tool drift")


def git(*args):
    return subprocess.check_output(["git", "--no-replace-objects", *args])


def digest(revision):
    require(re.fullmatch("[0-9a-f]{40}", revision))
    result = hashlib.sha256()
    for file in FILES:
        path = "tools/release/" + file
        entry = git("ls-tree", revision, "--", path).decode().strip()
        require(re.fullmatch(r"100(?:644|755) blob [0-9a-f]{40}\t" + re.escape(path), entry))
        result.update(hashlib.sha256(git("cat-file", "blob", revision + ":" + path)).digest())
    return result.hexdigest()


def api(path, body=None):
    args = ["gh", "api", "repos/" + REPO + "/" + path]
    if body is not None:
        args.extend(["--method", "POST", "--input", "-"])
    data = subprocess.check_output(args, input=json.dumps(body).encode() if body else None)
    return json.loads(data) if data else None


def restricted(env, tag):
    info = api(env)
    require(info["name"] == env.split("/")[-1] and info["can_admins_bypass"] is False
            and info["deployment_branch_policy"] == dict(protected_branches=False, custom_branch_policies=True)
            and [r["type"] for r in info["protection_rules"]] == ["branch_policy"])
    policies = api(env + "/deployment-branch-policies")
    policy, = policies["branch_policies"]
    require(policies["total_count"] == 1 and policy["name"] == tag and policy["type"] == "tag")


def stage_reviewed(root, reviewed, target):
    for name in FILES:
        path = "tools/release/" + name
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_bytes(git("cat-file", "blob", reviewed + ":" + path))
    for path in ("sdk/version.json", "sdk/release-plan.json", "sdk/web/package.json",
                 "sdk/protocol/package.json", ".github/workflows/sdk-preview-release.yml",
                 ".github/workflows/sdk-execute.yml"):
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_bytes(git("cat-file", "blob", target + ":" + path))


def read_only_preflight(base, reviewed, target, tag):
    require(Path(git("rev-parse", "--show-toplevel").decode().strip()).resolve()
            == Path(__file__).resolve().parents[2])
    require(git("rev-parse", "HEAD").decode().strip() == base and not git("status", "--porcelain"))
    npm = shutil.which("npm")
    if not npm or Path(npm).resolve().name != "npm-cli.js" or not shutil.which("node") or not os.getenv("HOME"):
        raise ValueError("Expected trusted Node, HOME and npm resolving to npm-cli.js before registry access")
    with tempfile.TemporaryDirectory() as temp:
        stage_reviewed(Path(temp), reviewed, target)
        code = """
import sys
from pathlib import Path
sys.path.insert(0, str(Path('tools/release').resolve()))
import registry_receipt as r
r.require(r.registry.coordinates() == {r.registry.WEB: sys.argv[1], r.registry.PROTOCOL: sys.argv[1]})
r.local_check('')
"""
        result = subprocess.run([sys.executable, "-I", "-B", "-c", code, tag[1:]], cwd=temp,
                                env={k: os.environ[k] for k in ("HOME", "PATH")}, stderr=subprocess.DEVNULL)
        if result.returncode:
            raise ValueError("Read-only registry preflight failed before tool registration")


def configure(reviewed, target, tag, create_for, tested, checks):
    from tools.release.version_pr import evidence, renewal, unpublished
    require(not os.getenv("GITHUB_ACTIONS") and not os.getenv("CI"))
    require(re.fullmatch(r"v(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}", tag))
    pin = digest(reviewed)
    require(digest(target) == pin)
    base, head = git("show", "-s", "--format=%P", target).decode().split()
    verified_base, pr = evidence(target, tested, checks, tag[1:])
    require(verified_base == base)
    git("merge-base", "--is-ancestor", reviewed, base)
    require(digest(base) == pin and digest(head) == pin)
    version = lambda rev: json.loads(git("cat-file", "blob", rev + ":sdk/version.json"))["version"]
    require("v" + version(target) == tag)
    prior = version(base)
    if prior == tag[1:]:
        require(renewal(pr))
        from tools.release.continuation import check_workflows
        check_workflows(base, target, tag)
        unpublished(prior)
    else:
        require(tuple(map(int, prior.split("."))) < tuple(map(int, tag[1:].split("."))))
    actor = subprocess.check_output(["gh", "api", "user", "--jq", ".login"], text=True).strip()
    require(actor == "luckievan" and api("collaborators/" + actor + "/permission")["permission"] == "admin")
    require(api("branches/main")["commit"]["sha"] == target and not api("git/matching-refs/tags/" + tag))
    env = "environments/axiom-release-" + tag[1:].replace(".", "")
    restricted(env, tag)
    variables = env + "/variables"
    page = api(variables + "?per_page=100")
    require(page["total_count"] == len(page["variables"]))
    found = [v for v in page["variables"] if v["name"] == KEY]
    require((not found and create_for == tag) or (len(found) == 1 and found[0]["value"] == pin))
    read_only_preflight(base, reviewed, target, tag)
    if not found:
        # Create-only. A race or lost response must stop here. Never PATCH.
        require(api("branches/main")["commit"]["sha"] == target and not api("git/matching-refs/tags/" + tag))
        api(variables, dict(name=KEY, value=pin))
    restricted(env, tag)
    receipt = api(variables + "/" + KEY)
    require(receipt["name"] == KEY and receipt["value"] == pin
            and api("branches/main")["commit"]["sha"] == target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reviewed", required=True, help="Independently approved tool merge on main")
    parser.add_argument("--target", required=True)
    parser.add_argument("--tested", required=True)
    parser.add_argument("--checks", type=int, required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--create-for", help="Exact new tag with explicit first-create authorization")
    configure(**vars(parser.parse_args()))
