#!/usr/bin/env python3
"""Conservative, union-based routing for the PR workflow."""
import json
import subprocess
import sys

LANES = frozenset({"docs", "skill", "plugin", "mcp", "protocol_package",
                   "core", "web", "windows", "android", "apple", "ci",
                   "infrastructure", "semantic_producer", "skia_producer"})
CORE = frozenset({"core", "web", "windows", "android", "apple"})


def classify(paths):
    """Return the union of affected lanes; unrecognized paths require all lanes."""
    if not paths:
        return set(LANES)
    result = set()
    for path in paths:
        if not path or path.startswith("/") or ".." in path.split("/"):
            return set(LANES)
        if path == ".github/routing/README.md":
            result.add("docs")
        elif path in ("tools/ci/test_pr_gate.py", "tools/ci/test_classify.py",
                      "tools/ci/test_native_verification.py", "tools/ci/test_mcp_artifact.py"):
            result.add("ci")
        elif path.startswith((".github/", "tools/ci/")):
            if path in (".github/workflows/sdk-preview-release.yml", "tools/ci/protocol_package.py"):
                result.add("protocol_package")
            result |= CORE | {"ci", "infrastructure"}
            if path in (".github/workflows/semantic-sdk-producer.yml", ".github/workflows/semantic-sdk-producer-contract.yml"):
                result.add("semantic_producer")
            if path in (".github/workflows/skia-sdk-r1-full-producer.yml", ".github/workflows/r1-full-producer-contract.yml", ".github/workflows/r1-full-consumer-validation.yml"):
                result.add("skia_producer")
            if path in (".github/workflows/sdk-preview-release.yml", ".github/routing/web-pr.sh", "tools/ci/test_mcp_sdk.py"):
                result.add("mcp")
        elif path.startswith(("tools/release/mcp_package.py", "tools/release/tests/test_mcp_package.py")):
            result |= {"mcp", "ci"}
        elif path.startswith("sdk/protocol/"):
            result.add("protocol_package")
        elif path.startswith(("tools/release/protocol_", "tools/release/tests/test_protocol_")):
            result.add("protocol_package")
        elif path.startswith("skills/"):
            result.add("skill")
        elif path.startswith("verification/scene_skill/"):
            result.add("skill")
        elif path.startswith("plugins/"):
            result.add("plugin")
        elif path.startswith("packages/axiom-mcp/"):
            result.add("mcp")
        elif path.startswith("docs/") or path in ("README.md", "AGENTS.md"):
            result.add("docs")
        elif path.startswith(("sdk/web/", "verification/sdk_js/")):
            result.add("web")
        elif path.startswith("sdk/windows/include/"):
            result |= CORE
        elif path.startswith(("sdk/windows/", "verification/sdk_windows_dll/", "verification/native/platform/windows/")):
            result.add("windows")
        elif path.startswith(("sdk/react-native-macos/", "sdk/macos/", "runtime/platform/macos/",
                              "runtime/platform/apple/macos/", "verification/sdk_macos/")):
            # Desktop macOS is not a required product target. Keep a cheap
            # whitespace check while preserving shared Apple and iOS coverage.
            result.add("docs")
        elif path.startswith(("sdk/react-native-android/", "runtime/platform/android/", "verification/native/platform/android/")):
            result.add("android")
        elif path.startswith(("sdk/react-native-ios/", "runtime/platform/apple/", "verification/native/platform/apple/")):
            result.add("apple")
        elif path.startswith(("tools/semantic/", "tools/sdk/")):
            result |= CORE | {"infrastructure", "semantic_producer"}
        elif path.startswith("tools/skia/"):
            result |= CORE | {"infrastructure", "skia_producer"}
        elif path in ("deps.lock.json", "semantic-sdk.lock.json", "semantic-toolchain.lock.json",
                      "r1-full-skia-sdk.lock.json", "skia-sdk.lock.json", "tools/setup_build_environment.py",
                      "tools/bootstrap_deps.py", "tools/semantic_sdk.py", "tools/semantic_fetch.py",
                      "tools/update_semantic_lock.py", "runtime/semantic/CMakeLists.txt"):
            result |= CORE | {"infrastructure"}
        elif path.startswith("schema/axiom/v1/"):
            result |= CORE | {"protocol_package"}
        elif path.startswith(("runtime/", "schema/", "sdk/", "verification/", "cmake/")) or path in (
            "CMakeLists.txt", "CMakePresets.json",
        ):
            result |= CORE
        elif path.startswith(("tools/release/", "demos/", "apps/", "tests/", "assets/")):
            result |= CORE
        else:
            return set(LANES)
    return result


def changed_paths(base, head, expected_count=None):
    # --no-renames reports both old and new names, including paths with newlines.
    # Comparing exact revisions avoids API pagination and path-filter limits.
    merge_base = subprocess.check_output(["git", "merge-base", base, head]).decode("ascii").strip()
    if expected_count is not None:
        # GitHub counts a rename once. Compare a rename-aware diff count to the
        # event total before using the rename-disabled list for routing.
        names = subprocess.check_output(["git", "diff", "--name-status", "-z", "-M", merge_base, head, "--"]).split(b"\0")
        i = count = 0
        while i < len(names) - 1:
            status = names[i].decode("ascii")
            i += 3 if status.startswith(("R", "C")) else 2
            count += 1
        if i != len(names) - 1 or count != expected_count:
            raise ValueError("diff does not match PR changed-file count")
    data = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", merge_base, head, "--"])
    if data and not data.endswith(b"\0"):
        raise ValueError("incomplete git diff")
    return [p.decode("utf-8", "strict") for p in data.split(b"\0") if p]


def gate(selection, results):
    """Require success for each selected lane and a well-formed selection."""
    return (bool(selection) and selection <= LANES and
            all(results.get(lane) == "success" for lane in selection))


def needs_simulator(paths):
    # Only ordinary shared implementation changes qualify for device-only checks.
    shared = ("runtime/semantic/", "runtime/scene/", "runtime/render/", "runtime/control/",
              "runtime/input/", "runtime/ink/", "runtime/interaction/", "runtime/text/",
              "runtime/composition/", "runtime/foundation/", "sdk/common/")
    return not paths or not all(
        path.startswith("docs/") or
        (path.startswith(shared) and path.endswith((".cpp", ".cc", ".hpp", ".h"))
         and not any(part in path.lower() for part in ("apple", "ios", "metal", "simulator", "..")))
        for path in paths)


def main():
    if len(sys.argv) not in (3, 4):
        raise SystemExit("usage: classify.py BASE HEAD [CHANGED_FILE_COUNT]")
    try:
        count = int(sys.argv[3]) if len(sys.argv) == 4 else None
        paths = changed_paths(sys.argv[1], sys.argv[2], count)
        selected = classify(paths)
    except (subprocess.SubprocessError, OSError, UnicodeError, ValueError):
        paths = []
        selected = set(LANES)
    print(json.dumps({"selected": sorted(selected), "simulator": needs_simulator(paths)}))


if __name__ == "__main__":
    main()
