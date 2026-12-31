#!/usr/bin/env python3
"""Conservative, union-based routing for the PR workflow."""
import json
import re
import subprocess
import sys

LANES = frozenset({"web_server", "rnw", "windows_remote", "cli", "headless", "skia_tests", "identity", "mac_host", "rn", "macos", "live", "docs", "skill", "plugin", "mcp", "protocol_package",
                   "core", "web", "windows", "android", "apple", "ci", "release",
                   "infrastructure", "semantic_producer", "skia_producer"})
# PR verification for reproduced version metadata; formal release has separate gates.
VERSION_CHECKS = frozenset({"web"})
WEB = frozenset({"web", "plugin", "mcp"})
NATIVE = frozenset({"windows", "android", "apple", "rn"})
CORE = WEB | NATIVE | {"core", "protocol_package", "skill", "macos", "live", "rnw", "headless", "web_server"}
PLATFORMS = {"android": "android", "ios": "apple", "windows": "windows", "macos": "macos", "web": "web"}


# Exact paths only. These configure the main runners, not SDK inputs.
# mac-tools and mac-checkout also serve trusted release jobs, so keep
# the CI boundary/queue tests alongside the hosted Darwin shell checks.
MAC_HOST = frozenset({
    ".github/workflows/main-local-mac.yml",
    ".github/routing/mac-checkout.sh",
    ".github/routing/mac-identity.sh",
    ".github/routing/mac-tools.sh",
    ".github/routing/main-mac-python.cjs",
    ".github/routing/main-mac-python.test.cjs",
})
RN_RELEASE = ".github/workflows/rn-sdk-release.yml"
SDK_RELEASE = ".github/workflows/sdk-preview-release.yml"
MAIN_WIN = ".github/workflows/main-local-win.yml"
RELEASE = frozenset({
    ".github/workflows/sdk-mosapi.yml", "tools/release/mosapi.py", "tools/release/tests/test_mosapi.py",
    "tools/release/version_pr.py", "tools/release/trusted_pin.py", "tools/release/tests/test_version_pr.py",
    "tools/release/web_2120.py", "tools/release/tests/test_web_2120.py",
    ".github/workflows/web-only.yml", "tools/release/web_only.py", "tools/release/tests/test_web_only.py",
    ".github/workflows/web-formal.yml", "tools/release/web_formal.py", "tools/release/tests/test_web_formal.py",
    RN_RELEASE, SDK_RELEASE, ".github/workflows/sdk-execute.yml",
    ".github/workflows/rn-execute.yml", ".github/workflows/release-source.yml",
    ".github/workflows/web-preview-registry-readback.yml",
    "tools/release/consumer_package.py", "tools/release/preview_package.py",
    "tools/release/npm_publish.py", "tools/release/npm_preview_readback.py",
    "tools/release/registry_receipt.py", "tools/release/registry_preflight.py",
    "tools/release/web_first.py", "tools/release/web_put.cjs", "tools/release/exchange.py",
    "tools/release/tests/test_registry_preflight.py",
    "tools/release/tests/test_web_first.py", "tools/release/tests/test_exchange.py",
    "tools/release/local_delivery.py", "tools/release/wecom_release.py",
    "tools/release/tests/test_consumer_package.py", "tools/release/tests/test_local_delivery.py",
    "tools/release/tests/test_mcp_package.py", "tools/release/tests/test_native_development_signing.py",
    "tools/release/tests/test_npm_preview_readback.py", "tools/release/tests/test_npm_publish.py",
    "tools/release/tests/test_preview_package.py", "tools/release/tests/test_version_identity.py",
    "tools/release/tests/test_wecom_release.py",
})
# Consumed by the Linux classifier, its replay and the final gate. Keep this
# exact: adjacent files prepare SDKs, execute platform jobs or verify receipts.
PR_PLAN_INPUTS = frozenset({
    "tools/ci/classify.py", "tools/ci/test_classify.py",
    "tools/ci/version_scope.py", "tools/ci/test_scope.py",
    "tools/ci/pr_gate.py", "tools/ci/test_pr_gate.py", "tools/ci/test_pr_no_mac.py",
    "tools/ci/impact.py", "tools/ci/test_impact.py",
    "tools/ci/targets.py", "tools/ci/test_targets.py", "tools/ci/policy/targets.json",
    "tools/ci/render_routes.py", "tools/ci/test_render_routes.py",
    "tools/ci/apple_targets.py", "tools/ci/test_apple_targets.py",
    "tools/ci/test_mac_consumers.py", "tools/ci/test_mac_schedule.py", "tools/ci/test_build_boundary.py",
    "tools/ci/policy/history.tsv", "tools/ci/policy/mode", "tools/ci/policy/notices.txt",
    ".github/workflows/pr-gate.yml",
})
CI_ONLY = PR_PLAN_INPUTS | frozenset({
    "tools/ci/test_native_verification.py",
    "tools/ci/test_pr_apple.py", "tools/ci/test_pr_ios.py", "tools/ci/test_windows_warm.py",
    ".github/routing/pr-equivalent.cjs", ".github/routing/pr-capacity.test.cjs",
    ".github/routing/pr_apple.py", ".github/routing/pr_summary.py",
    ".github/routing/apple-result.cjs", ".github/routing/apple-result.test.cjs",
    "tools/release/tests/release-entry.test.cjs",
    ".github/routing/sdk_route.py", "tools/release/tests/release-mac.test.cjs",
    ".github/workflows/pr-capacity.yml", ".github/workflows/pr-apple-controller.yml",
    ".github/workflows/pr-apple-check.yml", ".github/workflows/sdk-route.yml",
    ".github/routing/main-route.cjs",  # main assignment, tested with both runner identities
    ".github/routing/main-route.test.cjs",
    "tools/release/tests/test_sdk_queue.py",
    "tools/release/tests/test_sdk_routing.py",
    "tools/release/tests/parent-read.test.cjs",
    "tools/release/tests/test_stage_locked_assets.py",
    "tools/release/tests/test_locked_build_tools.py",
    "verification/tests/test_ci_trigger_boundaries.py",
    "verification/tests/test_artifact_retention_policy.py",
    "verification/tests/test_check_docs.py",
})


# Only mask the indented bodies of known pre-checkout steps. Keep the headers,
# step order and every other line, including permissions and sibling steps.
IDENTITY_STEP = re.compile(
    r"^(      - (?:&(?:parent|verify-delivery-mac)\n        )?"
    r"name: Verify (?:parent and runner|release Mac|Windows desktop machine) before checkout\n)"
    r"(?:        [^\n]*\n|\n)+", re.MULTILINE)


VERIFY_NATIVE = "tools/ci/verify_native_sdk.py"
APPLE_HOST = {".github/routing/" + path for path in (
    "pr-build.sb", "pr-build.sh", "pr-sandbox.sh", "mac_policy.py",
)} | {".github/workflows/pr-apple-local.yml", "tools/release/tests/test_mac_policy.py"}

ROUTING_BLOCKS = {
    VERIFY_NATIVE: re.compile(
        r"^(                and env.get\('RUNNER_NAME'\) in )\('[a-zA-Z0-9-]+', '[a-zA-Z0-9-]+'\)$", re.M),
    RN_RELEASE: IDENTITY_STEP,
    SDK_RELEASE: IDENTITY_STEP,
    MAIN_WIN: IDENTITY_STEP,
    ".github/workflows/main-regression.yml": re.compile(
        r"^(  route_(?:mac|win):\n)(?:    [^\n]*\n|\n)+", re.MULTILINE),
}


def routing_changes(paths, ancestor, head):
    candidates = set(paths) & ROUTING_BLOCKS.keys()
    result = set()
    for path in candidates:
        old, new = (subprocess.check_output(["git", "show", f"{rev}:{path}"]).decode()
                    for rev in (ancestor, head))
        block = ROUTING_BLOCKS[path]
        if old != new and block.sub(r"\1", old) == block.sub(r"\1", new):
            result.add(path)
    return result


MAC_LANES = frozenset({"apple", "mac_host", "macos", "headless"})


def mac_mode(selection):
    lanes = MAC_LANES.intersection(selection)
    if "headless" in lanes:
        return "headless"
    if not lanes:
        return "none"
    # Only a standalone lane can use the existing explicitly reviewed route.
    return "single" if len(lanes) == 1 else "hosted"


def _owners(paths, *, routing_only=frozenset(), unknown=None):
    """Return known affected lanes and use Web for unrecognized paths."""
    if not paths:
        return {"web"}
    result = set()
    for path in paths:
        if not path or path.startswith("/") or ".." in path.split("/"):
            if unknown is not None:
                unknown.append(path)
            result.add("web")
            continue
        if path.startswith("docs/") or path in ("README.md", "AGENTS.md", ".github/routing/README.md"):
            result.add("docs")
        elif path in ("demos/react-native/hosts/.gitignore", ".gitignore") or (
                path.endswith("/README.md") and path.startswith((
                    "demos/", "tools/windows-remote/", "verification/", "tools/axiom-cli/", "tools/command-contract/",
                    "packages/axiom-mcp/", "packages/axiom-live/"))):
            result.add("docs")
        elif path.startswith("tools/windows-remote/") or path == "tools/release/tests/test_windows_remote_package.py":
            result |= {"windows_remote", "rn"}
        elif path == ".github/workflows/p1-windows-native.yml":
            result |= {"ci", "rn"}
        elif path in ("tools/ci/check_skia_result.py", "tools/ci/skia_selection.py",
                      ".github/workflows/r1-full-producer-contract.yml"):
            result |= {"ci", "skia_producer", "skia_tests"}
        elif path in APPLE_HOST or (path == VERIFY_NATIVE and path in routing_only):
            result |= {"ci", "mac_host", "apple", "macos"}
        elif path in ("demos/web/serve.py", "verification/sdk_js/test_server.py", "tools/ci/web_server.py"):
            result |= {"web", "web_server"}
        elif path in (".github/workflows/pr-mac.yml", "tools/ci/pr_mac.py"):
            result |= MAC_LANES | {"ci", "web", "mcp"}
        elif path == "tools/ci/headless_native.py":
            result |= {"ci", "macos", "headless", "web", "mcp"}
        elif path.startswith(("packages/axiom-mcp/headless/", "verification/w12-sessions/",
                              "verification/w5-headless/", "verification/w6-project/managed-owner.",
                              "verification/w6-project/native-roundtrip.",
                              "packages/axiom-mcp/test/headless-gateway.",
                              "packages/axiom-mcp/test/headless-service.",
                              "packages/axiom-mcp/test/headless-project.",
                              "packages/axiom-mcp/test/headless-multiboard.")):
            result.add("headless")
        elif path.startswith(("tools/axiom-cli/", "verification/native-mcp-c3/")):
            result.add("cli")
            if path.endswith((".mjs", ".ts")) or "/mcp/" in path:
                result.add("mcp")
        elif path.startswith(("tools/command-contract/", "verification/command-contract/",
                              "verification/w11-contracts/")):
            result |= {"cli", "mcp", "web", "rn"}
        elif path.startswith("verification/web-commands/"):
            result |= {"web", "mcp"}
        elif path == "tools/release/chrome_probe.mjs":
            result.add("web")
        elif path == "tools/release/build_preview.py":
            result |= {"web", "windows", "rnw", "mcp", "release"}
        elif path == ".github/routing/web-pr.sh":
            result |= {"ci", "release", "web", "web_server", "mcp"}
        elif path == ".github/routing/native-windows.cmd":
            result |= {"ci", "release", "windows", "rnw", "rn"}
        elif path == ".github/routing/native-mac.sh":
            result |= {"ci", "release", "apple", "macos", "android", "rn"}
        elif path == ".github/workflows/r1-full-consumer-validation.yml":
            result |= {"ci", "skia_producer"}
        elif path.startswith("tools/skia/tests/"):
            result.add("skia_tests")
        elif path == "tools/skia/fetch.py":
            result |= NATIVE | {"macos", "web", "skia_producer"}
        elif path == "r1-full-skia-sdk.lock.json":
            result |= CORE | {"infrastructure", "skia_producer"}
        elif path == "packages/axiom-mcp/test/headless-browser.test.mjs":
            result |= {"headless", "mcp"}
        elif path.startswith(("tools/ci/test_mcp_", "tools/release/mcp_package.py",
                              "packages/axiom-mcp/",
                              "verification/mcp-p0-e2e/")):
            result.add("mcp")
        elif path.startswith(("packages/axiom-live/", "packages/axiom-live-protocol/")):
            result |= {"live", "mcp", "rn", "web"}
        elif path.startswith(("skills/", "verification/scene_skill/")):
            result.add("skill")
        elif path.startswith("plugins/"):
            result.add("plugin")
        elif path == "tools/ci/validate_special.py":
            result |= {"skill", "plugin", "ci"}
        elif path in MAC_HOST:
            result |= {"ci", "mac_host"}
        elif path in CI_ONLY:
            result.add("ci")
        elif path in routing_only:
            result.add("ci")
        elif path in ("sdk/release-plan.json", "tools/release/rn_publish.py",
                      "tools/release/tests/test_rn_publish.py", "tools/release/rn_demo.py"):
            result |= {"ci", "release", "rn"}
        elif path in RELEASE or path in {
                ".github/routing/registry-proof.cjs",
                ".github/workflows/sdk-registry-check.yml", "tools/release/registry_reader.cjs",
                "tools/release/age_tool.py", "tools/release/tests/test_age_tool.py",
                "tools/release/candidate.py", "tools/release/tests/test_candidate.py",
                ".github/routing/linux-wheels.txt", ".github/routing/locked-wheels.py",
                ".github/routing/hosted-linux.sh", "tools/release/tests/test_release_plan.py"}:
            result |= {"ci", "release"}
        elif path == MAIN_WIN:
            result |= {"ci", "windows", "rn"}
        elif path == ".github/routing/apple-adapter.sh":
            result |= {"ci", "apple"}
        elif path.startswith((".github/", "tools/ci/")):
            result |= CORE | {"ci", "infrastructure"}
            if "semantic" in path:
                result.add("semantic_producer")
            if "skia" in path or "r1-full" in path:
                result.add("skia_producer")
        elif path.startswith(("sdk/protocol/", "tools/release/protocol_", "tools/release/tests/test_protocol_")):
            result.add("protocol_package")
        elif path.startswith(("sdk/ios/", "runtime/platform/apple/ios/", "verification/sdk_ios/")):
            result |= {"apple", "rn"}
        elif path.startswith(("sdk/web/", "runtime/platform/web/")):
            result |= WEB
        elif path == "verification/sdk_web_diagnostic/demo-project.test.mjs":
            result.add("rn")
        elif path.startswith(("verification/sdk_js/", "verification/sdk_web_", "demos/web/")):
            result.add("web")
            if path.startswith("demos/web/"):
                result.add("live")
        elif path.startswith(("sdk/react-native-", "demos/react-native/hosts/")):
            platform = path.removeprefix("sdk/react-native-").removeprefix("demos/react-native/hosts/").split("/")[0]
            if platform not in PLATFORMS:
                return set(LANES)
            result |= {"rn", PLATFORMS[platform]}
        elif path.startswith(("sdk/react-native/android/", "sdk/react-native/windows/")):
            result |= {"rn", path.split("/")[2]}
        elif path.startswith(("sdk/react-native/apple/", "sdk/react-native/AxiomReactNative.podspec")):
            result |= {"rn", "apple", "macos"}
        elif path.startswith(("sdk/react-native/native/", "sdk/react-native/react-native.config.")):
            result |= NATIVE | {"macos"}
        elif path.startswith(("sdk/react-native/", "demos/react-native/", "verification/sdk_rn_",
                              "verification/sdk_react_native_", "tools/release/tests/test_demo_hosts.py")):
            result.add("rn")
            if path.startswith("verification/sdk_react_native_android_module/"):
                result.add("android")
        elif path.startswith("sdk/windows/include/"):
            result |= CORE
        elif path.startswith(("sdk/windows/", "runtime/platform/windows/")):
            result |= {"windows", "rn"}
        elif path.startswith(("verification/sdk_windows_dll/", "verification/native/platform/windows/",
                              "verification/sdk_cpp_windows/", "demos/windows-cpp/", "apps/windows_annotation/")):
            result.add("windows")
        elif path.startswith(("sdk/macos/", "runtime/platform/macos/", "runtime/platform/apple/macos/",
                              "verification/sdk_macos/")):
            result |= {"macos", "rn"}
        elif path.startswith(("sdk/android/", "runtime/platform/android/", "verification/native/platform/android/")):
            result |= {"android", "rn"}
        elif path.startswith(("runtime/platform/apple/", "verification/native/platform/apple/")):
            result |= {"apple", "macos", "rn"}
        elif path.startswith("demos/shared/") or path == "tools/release/demo_package.py":
            result |= {"web", "windows", "rn", "live"}
        elif path.startswith(("sdk/native/", "tools/release/native_package.py",
                              "tools/release/tests/test_native_package.py", "tools/release/build_native_sdk.py")):
            result |= NATIVE | {"macos"}
        elif path.startswith("sdk/api/"):
            result |= WEB | {"rn", "skill"}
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
            if unknown is not None:
                unknown.append(path)
            result.add("web")
    return result


def rnw_consumer(path):
    """Source inputs of the standalone RNW build, independent of the RN JS tests."""
    return (path.startswith(("demos/react-native/hosts/windows/", "demos/react-native/live-windows/",
                             "sdk/react-native/windows/", "sdk/react-native/native/", "sdk/react-native-windows/",
                             "sdk/native/", "sdk/windows/", "runtime/platform/windows/",
                             "packages/axiom-live/", "packages/axiom-live-protocol/",
                             "tools/windows-remote/build_rnw.ps1", "packages/axiom-mcp/src/live-rpc.ts",
                             "packages/axiom-mcp/src/live.ts"))
            or path in (".github/workflows/p1-windows-native.yml", "tools/release/build_native_sdk.py",
                        "tools/release/age_tool.py", "demos/react-native/prepare.py",
                        "sdk/react-native/react-native.config.cjs", "sdk/react-native/package.json",
                        "demos/react-native/package.json", "demos/react-native/package-lock.json")
            or (path.startswith("packages/axiom-mcp/src/") and "wire" in path))


def classify(paths, *, routing_only=frozenset(), unknown=None):
    selected = _owners(paths, routing_only=routing_only, unknown=unknown)
    if "sdk/version.json" in paths:
        selected |= VERSION_CHECKS
    if any(rnw_consumer(p) and _owners([p]) != {"docs"} for p in paths):
        selected.add("rnw")
    return selected


def server_checks_only(paths, ancestor, head):
    """Recognize an additive Web check in an otherwise unchanged hosted Mac DAG."""
    workflow, validator = ".github/workflows/pr-mac.yml", "tools/ci/pr_mac.py"
    if not {workflow, validator, "verification/sdk_js/test_server.py"} <= set(paths):
        return set()
    if __package__:
        from .version_scope import blob
    else:
        from version_scope import blob
    old = blob(ancestor, validator)
    expected = old.replace('"install", "build", "tests"', '"install", "server", "build", "tests"', 1)
    if expected == old or blob(head, validator) != expected:
        return set()
    old, new = blob(ancestor, workflow), blob(head, workflow)
    # Only an added server step with a fixed dependency and exact commands can
    # narrow the bundle. All permissions, siblings, runners and other gates stay byte-identical.
    step = re.compile(
        r"      - name: [A-Za-z ]+\n        id: server\n"
        r"""        if: "!cancelled\(\) && steps.install.outcome == 'success'"\n"""
        r"        env:\n          PYTHONUTF8: '1'\n        run: \|\n"
        r"          python -m unittest verification\.sdk_js\.test_server -v\n"
        r"          python tools/release/demo_package\.py --web-sdk packages/axiom-mcp/node_modules/@mostorm/axiom --output out/ci-web-demo\n"
        r"          python verification/sdk_js/test_server\.py --demo out/ci-web-demo\n"
        r"""      - id: build\n        if: "!cancelled\(\) && steps.server.outcome == 'success'"\n""")
    previous = """      - id: build\n        if: "!cancelled() && steps.install.outcome == 'success'"\n"""
    restored, count = step.subn(previous, new)
    return {workflow, validator} if count == 1 and restored == old else set()


def changed_paths(base, head, expected_count=None):
    return diff_paths(find_merge_base(base, head), head, expected_count)


def find_merge_base(base, head):
    return subprocess.check_output(["git", "merge-base", base, head]).decode("ascii").strip()


def diff_paths(merge_base, head, expected_count):
    # --no-renames reports both old and new names, including paths with newlines.
    # Comparing exact revisions avoids API pagination and path-filter limits.
    if expected_count is not None:
        # GitHub counts a rename once. Compare a rename-aware diff count to the
        # event total before using the rename-disabled list for routing.
        names = subprocess.check_output(["git", "diff", "--name-status", "-z", "-M", merge_base, head, "--"]).split(b"\0")
        if not names or names[-1]:
            raise ValueError("incomplete status diff")
        expected_paths = set()
        i = count = 0
        while i < len(names) - 1:
            status = names[i].decode("ascii")
            width = 3 if status.startswith(("R", "C")) else 2
            expected_paths.update(names[i+1:i+width])
            i += width
            count += 1
        if i != len(names) - 1 or count != expected_count:
            raise ValueError("diff does not match PR changed-file count")
    data = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", merge_base, head, "--"])
    if data and not data.endswith(b"\0"):
        raise ValueError("incomplete git diff")
    paths = [p.decode("utf-8", "strict") for p in data.split(b"\0") if p]
    if expected_count is not None and (len(paths) < expected_count or
            set(p.encode() for p in paths) != expected_paths):
        raise ValueError("inconsistent diff paths")
    return paths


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


def plan(base, head, count=None):
    reasons = []
    try:
        ancestor = find_merge_base(base, head)
        paths = diff_paths(ancestor, head, int(count) if count is not None else None)
        if not paths:
            raise ValueError("empty diff")
        routing = routing_changes(paths, ancestor, head)
        if __package__:
            from .version_scope import CANDIDATES, reconstructed
        else:
            from version_scope import CANDIDATES, reconstructed
        version = reconstructed(paths, ancestor, head)
        server = server_checks_only(paths, ancestor, head)
        selected = set()
        rotation = {SDK_RELEASE, ".github/workflows/sdk-execute.yml",
                    "tools/release/tests/release-entry.test.cjs"}
        # Only the exact three-file rotation can pass the renewal validator.
        # A broader workflow edit keeps its ordinary per-file obligations.
        renewal = rotation == set(paths)
        for path in paths:
            if path == SDK_RELEASE and renewal:
                lanes, rule = classify([path]) | VERSION_CHECKS, "reviewed handoff rotation"
            elif path in version:
                lanes, rule = {"web"}, "reproduced patch metadata"
                if path == "sdk/version.json":
                    lanes.update(VERSION_CHECKS)
            elif path in server:
                lanes, rule = {"ci", "web", "web_server"}, "additive installed Web check"
            else:
                unmapped = []
                lanes = classify([path], routing_only=routing, unknown=unmapped)
                rule = ("unknown path, Web fallback" if unmapped else
                        "metadata not reproduced, normal consumer checks" if path in CANDIDATES else
                        "shared input, all consumers" if CORE <= lanes else
                        "routing-only change" if path in routing else
                        "standalone server and installed Web SDK" if lanes == {"web", "web_server"} else
                        "documentation" if lanes == {"docs"} else
                        "release workflow and package contracts" if "release" in lanes else
                        "Linux PR planning, replay and gate contracts" if path in PR_PLAN_INPUTS else
                        "CI routing and gate contracts" if lanes == {"ci"} else
                        "RNW host or shared native dependency" if "rnw" in lanes else
                        "platform or package consumer")
            selected.update(lanes)
            reasons.append(dict(path=path, rule=rule, lanes=sorted(lanes)))
    except (subprocess.SubprocessError, OSError, UnicodeError, ValueError) as error:
        paths = []
        selected = {"web"}
        reasons.append(dict(rule="incomplete diff, Web fallback", detail=str(error), lanes=sorted(selected)))
    return dict(selected=sorted(selected), simulator=needs_simulator(paths), mac=mac_mode(selected), reasons=reasons)


def main():
    if len(sys.argv) not in (3, 4):
        raise SystemExit("usage: classify.py BASE HEAD [CHANGED_FILE_COUNT]")
    print(json.dumps(plan(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) == 4 else None)))


if __name__ == "__main__":
    main()
