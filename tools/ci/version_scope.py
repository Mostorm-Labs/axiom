"""Reproduce a patch sync from the base tree, without executing PR code or generators."""
import json
from pathlib import Path
import re
import subprocess

if __package__:
    from . import changelist
else:
    import changelist  # trusted tools/ci archive, without importing PR code

MCP = "packages/axiom-mcp/"
RN = "@mostorm/axiom-react-native"
WEB = "@mostorm/axiom"
PLATFORMS = ("ios", "macos", "windows", "android")
HOSTS = {f"demos/react-native/hosts/{name}/package-lock.json": name for name in PLATFORMS}
PACKAGES = ["sdk/" + name + "/package.json" for name in
            ("api", "web", "react-native", *("react-native-" + name for name in PLATFORMS))]
VERSION = "sdk/version.json"
PLAN = "sdk/release-plan.json"
DECLARATIONS = {"sdk/api/axiom.mjs", "sdk/api/axiom.d.mts",
                "sdk/api/internal/transport.d.mts", "sdk/web/axiom.d.mts"}
SDK = set(PACKAGES) | DECLARATIONS | {VERSION, "verification/w5-headless/controller.test.mjs"}
SERVER = {MCP + name for name in ("package.json", "package-lock.json", "src/server.ts",
                                  "src/live-stdio.ts", "src/gateway.ts", "test/headless-browser.test.mjs")}
README = {"sdk/react-native/README.md", MCP + "README.md", MCP + "headless/README.md"}
CANDIDATES = SDK | SERVER | README | HOSTS.keys() | {PLAN}
SEMVER = r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}"


def blob(ref, path):
    return subprocess.check_output(["git", "--no-replace-objects", "show", f"{ref}:{path}"]).decode()


def patch_pair(old, new, *, patch_only=False):
    if not re.fullmatch(SEMVER, old) or not re.fullmatch(SEMVER, new):
        raise ValueError("Invalid base version")
    if patch_only:
        prefix, patch = old.rsplit(".", 1)
        if new != old and new != f"{prefix}.{int(patch)+1}":
            raise ValueError("Not a historical patch sync")
    elif tuple(map(int, new.split("."))) < tuple(map(int, old.split("."))):
        raise ValueError("Version cannot move backwards")
    return old, new


def host_nodes(data, platform):
    common = data["packages"]["node_modules/" + RN]
    adapter = data["packages"]["node_modules/" + RN + "-" + platform]
    return [(common, "version"), (adapter, "version"), (adapter["dependencies"], RN)]


def render(path, source, sdk, mcp):
    """Only named fields in known internal packages may move. Keep all other bytes."""
    if path in README:
        for before, after in (sdk, mcp):
            source = source.replace(before, after)
        return source
    if not path.endswith(".json"):
        if path.startswith(MCP + "src/"):
            return source.replace("version:'" + mcp[0] + "'", "version:'" + mcp[1] + "'")
        before, after = sdk
        prefix = (r"(SDK_SEMVER[: =]+|SDK_VERSION[: =]+|readonly version:)"
                  if path in DECLARATIONS else r"(\.sdkVersion,\s*)")
        return re.sub(prefix + "'" + re.escape(before) + r"(?=(?:\.0)?')",
                      lambda match: match[1] + "'" + after, source)

    data = json.loads(source)

    def replace(obj, key, versions=sdk, prefix=""):
        if obj[key] != prefix + versions[0]:
            raise ValueError(f"Unsynchronized base in {path}")
        obj[key] = prefix + versions[1]

    if path in HOSTS:
        for obj, key in host_nodes(data, HOSTS[path]):
            replace(obj, key)
    elif path == PLAN:
        # No new opt-ins, exceptions, removed fields or stale plan activation.
        for key in data:
            if key not in ("reactNative", "unsignedWindows", "mcp"):
                raise ValueError("Unknown plan key")
            if data[key] == sdk[0]:
                replace(data, key)
    elif path.startswith(MCP):
        replace(data, "version", mcp)
        root = data
        if path.endswith("-lock.json"):
            root = data["packages"][""]
            replace(root, "version", mcp)
        # An MCP patch may keep its own previous SDK lock. Updating the
        # dependency as part of an SDK bump still requires the known old pin.
        if sdk[0] != sdk[1]:
            replace(root["dependencies"], WEB, prefix="^")
            if path.endswith("-lock.json"):
                replace(data["packages"]["node_modules/" + WEB], "version")
    else:
        replace(data, "version")
        if path.startswith("sdk/react-native-"):
            replace(data["dependencies"], RN)
        if path == "sdk/web/package.json":
            # This template intentionally uses a compact axiomFeatures object.
            return source.replace(f'\n  "version": "{sdk[0]}",', f'\n  "version": "{sdk[1]}",', 1)
    return json.dumps(data, indent=2, ensure_ascii=False) + "\n"


def reconstructed(paths, old, new, *, patch_only=False):
    """Reject a partial or contaminated sync as a unit. Route unrelated paths separately."""
    files = set(paths) & CANDIDATES
    if not files.intersection({VERSION, MCP + "package.json"}):
        return set()
    try:
        for ref in (old, new):
            entries = subprocess.check_output(["git", "--no-replace-objects", "ls-tree", "-z", ref, "--", *files]).split(b"\0")[:-1]
            if len(entries) != len(files) or any(not entry.startswith(b"100644 blob ") for entry in entries):
                return set()
        sdk, mcp = [patch_pair(*(json.loads(blob(ref, path))["version"] for ref in (old, new)),
                               patch_only=patch_only)
                    for path in (VERSION, MCP + "package.json")]
        if sdk[0] != sdk[1] and not ({"sdk/web/package.json", "sdk/api/package.json"} | DECLARATIONS | {VERSION}) <= files:
            return set()
        if mcp[0] != mcp[1] and not SERVER - {MCP + "test/headless-browser.test.mjs"} <= files:
            return set()
        # Historical PR evidence predates release notes. New SDK bumps must
        # add exactly one regular, canonical note and the complete sync.
        note = changelist.path(sdk[1])
        if sdk[0] != sdk[1] and (note in paths or changelist.git(
                "ls-tree", "--name-only", old, "--", "tools/ci/changelist.py") == b"tools/ci/changelist.py\n"):
            if (set(paths) != files | {note} or changelist.git("ls-tree", old, "--", note)
                    or mcp[0] != mcp[1]):
                return set()
            reviewed = changelist.at(new, sdk[1])
            changelist.ancestor(reviewed.base, reviewed.source)
            changelist.ancestor(reviewed.source, old)
            for path in CANDIDATES - files:
                source = blob(old, path)
                if render(path, source, sdk, mcp) != source:
                    return set()
            files.add(note)
        for path in files - {note}:
            source = blob(old, path)
            expected = render(path, source, sdk, mcp)
            actual = blob(new, path)
            if expected == source or expected != actual:
                return set()
        return files
    except (ValueError, KeyError, TypeError, subprocess.SubprocessError):
        return set()


def synchronized(paths, old, new):
    return bool(paths) and set(paths) == reconstructed(paths, old, new)


def validate_checkout():
    """Check the merged checkout too, excluding local Demo metadata."""
    from tools.release.version_identity import read_identity
    from tools.release.registry_preflight import coordinates, MCP as MCP_NAME

    def load(path):
        return json.loads(Path(path).read_text(encoding="utf-8"))

    value = read_identity(Path.cwd(), {})
    version = value["version"]
    if value["buildNumber"] != 0:
        raise ValueError("Source Build must be zero")
    for path in ("sdk/api/package.json", "sdk/web/package.json"):
        package = load(path)
        if package["version"] != version or package["buildNumber"] != value["buildNumber"]:
            raise ValueError(f"SDK identity mismatch in {path}")
    for path in DECLARATIONS:
        source = Path(path).read_text()
        if f"'{version}.0'" not in source or (path.startswith("sdk/api/axiom.") and f"'{version}'" not in source):
            raise ValueError(f"Declaration mismatch in {path}")
    selected = coordinates()
    package = load(MCP + "package.json")
    lock = load(MCP + "package-lock.json")
    dependency = lock["packages"]["node_modules/" + WEB]["version"]
    if (package["version"] != lock["version"] or lock["packages"][""]["version"] != package["version"]
            or package["dependencies"][WEB] != "^" + dependency
            or lock["packages"][""]["dependencies"] != package["dependencies"]
            or (MCP_NAME in selected and dependency != version)):
        raise ValueError("MCP lock or SDK dependency mismatch")


if __name__ == "__main__":
    validate_checkout()
