"""Recognize synchronized patch bumps by reconstructing every changed blob."""
import json
import re
import subprocess

MCP = "packages/axiom-mcp/"
PACKAGES = ["sdk/" + name + "/package.json" for name in
            ("api", "web", "react-native", "react-native-ios", "react-native-macos",
             "react-native-android", "react-native-windows")]
SDK = set(PACKAGES) | {"sdk/version.json", "sdk/api/axiom.mjs", "sdk/api/axiom.d.mts",
                       "sdk/api/internal/transport.d.mts", "sdk/web/axiom.d.mts",
                       "verification/w5-headless/controller.test.mjs"}
SERVER = {MCP + name for name in ("package.json", "package-lock.json", "src/server.ts",
                                  "src/live-stdio.ts", "src/gateway.ts", "test/headless-browser.test.mjs")}
README = {"sdk/react-native/README.md", MCP + "README.md", MCP + "headless/README.md"}


def blob(ref, path):
    return subprocess.check_output(["git", "show", f"{ref}:{path}"]).decode()


def synchronized(paths, old, new):
    if not SDK | SERVER <= set(paths) <= SDK | SERVER | README:
        return False
    try:
        for ref in (old, new):
            entries = subprocess.check_output(["git", "ls-tree", "-z", ref, "--", *paths]).split(b"\0")[:-1]
            if len(entries) != len(paths) or any(not entry.startswith(b"100644 blob ") for entry in entries):
                return False
        pairs = []
        for path in ("sdk/version.json", MCP + "package.json"):
            a, b = (json.loads(blob(ref, path))["version"] for ref in (old, new))
            if not re.fullmatch(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)", a):
                return False
            prefix, patch = a.rsplit(".", 1)
            if b != f"{prefix}.{int(patch)+1}":
                return False
            pairs.append((a, b))
        for path in paths:
            source = blob(old, path)
            expected = source
            for i, (before, after) in enumerate(pairs):
                if i and path not in SERVER | README:
                    continue
                if not i and path.startswith(MCP + "src/"):
                    continue
                # Match complete literals, never a substring of another dependency.
                if path in README:
                    expected = expected.replace(before, after)
                elif path.endswith(".json"):
                    keys = "version|@mostorm/axiom-react-native|@mostorm/axiom"
                    expected = re.sub(r'("(?:' + keys + r')": "\^?)' + re.escape(before) + r'(?=")',
                                      lambda m: m[1] + after, expected)
                else:
                    prefix = r"(version:\s*|SDK_SEMVER[ :=]+|SDK_VERSION[ :=]+|sdkVersion,\s*)"
                    expected = re.sub(prefix + "'" + re.escape(before) + r"(?=(?:\.0)?')",
                                      lambda m: m[1] + "'" + after, expected)
            if expected == source or expected != blob(new, path):
                return False
        return True
    except (ValueError, KeyError, TypeError, subprocess.SubprocessError):
        return False


def validate_checkout():
    """Check the merged checkout too, not just the two compared commits."""
    from pathlib import Path
    from tools.release.version_identity import read_identity

    def load(path):
        return json.loads(Path(path).read_text(encoding="utf-8"))

    value = read_identity(Path.cwd(), {})
    version = value["version"]
    for path in PACKAGES:
        package = load(path)
        if package["version"] != version or package["buildNumber"] != value["buildNumber"]:
            raise ValueError(f"SDK identity mismatch in {path}")
        if path.startswith("sdk/react-native-") and package["dependencies"]["@mostorm/axiom-react-native"] != version:
            raise ValueError(f"RN dependency mismatch in {path}")
    package = load(MCP + "package.json")
    lock = load(MCP + "package-lock.json")
    if (package["version"] != lock["version"] or lock["packages"][""]["version"] != package["version"]
            or package["dependencies"]["@mostorm/axiom"] != "^" + version
            or lock["packages"][""]["dependencies"] != package["dependencies"]
            or lock["packages"]["node_modules/@mostorm/axiom"]["version"] != version):
        raise ValueError("MCP lock or SDK dependency mismatch")


if __name__ == "__main__":
    validate_checkout()
