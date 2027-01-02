"""PR-only target selection. This module and its mode file come from the trusted base.

A lane selects an existing job. A task is an additional, independently receipted
obligation within that job. Build requirements do not propagate as API changes.
"""
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import subprocess

if __package__:
    from . import apple_targets, classify, mac_consumers, render_routes
else:
    import apple_targets
    import classify
    import mac_consumers
    import render_routes


# The executor key is fixed here. No path, expression or command comes from a PR.
# Each tuple lists the job that emits the receipt and its prerequisite lanes.
TASKS = {
    "g5-linux": ("target_linux", ""),
    "g5-windows": ("g5_windows", ""),
    "webgl": ("sdk", "web"),
    "web-races": ("sdk", "web mcp"),
    "rnw-link": ("rnw", "rn rnw"),
    "jni": ("android_adapter", "android"),
    "rn-android": ("android_adapter", "rn android"),
    "apple-runtime": ("mac", "apple macos"),
    "apple-host": ("mac", "macos"),
    "ink-work": ("mac", "macos"),
    "rn-ios": ("mac", "rn apple"),
    "rn-macos": ("mac", "rn macos"),
    "apple-build": ("mac", "apple macos"),
    "metal": ("mac", "apple macos"),
    "cli-mac": ("mac", "cli"),
    "cli-posix": ("target_linux", ""),
    "rn-apple": ("mac", "rn apple macos"),
    "native-abi": ("mac", "macos headless"),
    "materials": ("mac", "macos headless"),
    **{name: ("mac", "headless") for name in mac_consumers.ALL},
    "managed-web": ("mac", "headless web"),
    "managed-session": ("mac", "headless web mcp"),
    "project-roundtrip": ("mac", "headless web"),
    "project-cli": ("mac", "headless web"),
    "project-node": ("target_linux", "mcp web"),
    "gestures": ("target_linux", "ci"),
    "transforms": ("target_linux", "ci"),
    "embed-assets": ("target_linux", "web"),
    "windows-link": ("windows_native", "windows"),
    "command-contract": ("target_linux", "cli mcp web"),
    "native-link": ("rnw", "rnw windows"),
    **{task: ("mac", "macos") for task in render_routes.TESTS},
    "control": ("target_linux", "web"),
    "input": ("target_linux", "web"),
    "selection": ("target_linux", "web"),
    "commands": ("target_linux", "cli mcp rn web"),
    "protocol": ("protocol_package", "protocol_package"),
}
# Only dependency edges in this table affect execution order. A shared producer
# such as the Web ZIP remains a single job even for multiple consumers.
PREREQUISITES = {
    "metal": ("apple-build",),
    "rn-android": ("jni",),
    "project-roundtrip": ("project-node",),
    "managed-web": ("project-node", "project-cli"),
}


@dataclass(frozen=True)
class Boundary:
    lanes: str = ""
    tasks: str = ""
    consumers: tuple = ()


# Provider -> consumer of the exposed interface (not the link direction).
# Terminal lanes never recurse. Trace each edge once even for a shared cycle.
CONSUMERS = {
    # Exercise every private reduction in a real protected executor change.
    "executors": Boundary("ci cli", "webgl rnw-link jni apple-build native-abi materials ink-work "
                                "project-roundtrip project-cli managed-web managed-session control input selection protocol "
                                "gestures transforms native-link embed-assets " + " ".join(render_routes.DRIVERS)),
    "webgl": Boundary(tasks="webgl"),
    "web-races": Boundary(tasks="web-races"),
    "rnw-module": Boundary(tasks="rnw-link"),
    "graphics": Boundary("windows rn rnw", "rnw-link"),
    "metal": Boundary(tasks="metal"),
    "android-surface": Boundary("android rn", "jni"),
    "android-host": Boundary(tasks="rn-android"),
    "ios-toolchain": Boundary("ci apple"),
    "apple-reference": Boundary("ci apple"),
    "apple-host": Boundary(tasks="apple-host"),
    "ink-work": Boundary(tasks="ink-work"),
    "rn-ios": Boundary(tasks="rn-ios"),
    "rn-macos": Boundary(tasks="rn-macos"),
    "rn-apple": Boundary(tasks="rn-apple"),
    "rn-spec": Boundary("rn", consumers=("rnw-module", "rn-apple", "android-host")),
    "native": Boundary("cli windows ci", "native-abi apple-build",
                       ("rn-spec", "headless", "project")),
    "windows-abi": Boundary("ci windows rn rnw", "rnw-link"),
    # Both installed interfaces participate in opening and handing back
    # managed projects. A private render edge does not traverse this owner.
    "public-js": Boundary("rn web mcp plugin skill", consumers=("project",)),
    "project": Boundary(tasks="project-node", consumers=("owner",)),
    "owner": Boundary(tasks="project-roundtrip project-cli", consumers=("headless",)),
    "headless": Boundary("headless web"),
    "cli": Boundary("cli"),
    "gestures": Boundary(tasks="gestures"),
    "transforms": Boundary(tasks="transforms"),
    "selection": Boundary(tasks="selection"),
    "input": Boundary(tasks="input"),
    "control": Boundary(tasks="control"),
    "selection-port": Boundary(tasks="selection", consumers=("editor",)),
    "editor": Boundary("core web"),
    "input-port": Boundary(tasks="input", consumers=("editor",)),
    "control-port": Boundary("core", "control"),
    "session": Boundary("core web", consumers=("public-js", "native")),
    "shader": Boundary("web apple android windows", "webgl apple-build materials jni render-brush"),
    "command-contract": Boundary(tasks="commands"),
    "protocol-generated": Boundary(tasks="protocol"),
    "wire": Boundary("core", consumers=("protocol-generated", "session")),
    "runtime-abi": Boundary("ci docs"),
}

# Only these exact private files may replace their former owner. The last
# two columns bind that exception to a build or import site in both trees.
PRIVATE = {
    **apple_targets.PRIVATE,
    "runtime/render/tests/ink_v2_work_test.cpp":
        ("ink-work", "runtime/render/CMakeLists.txt", "add_test(NAME InkV2RetinaPreview COMMAND axiom_ink_v2_work_tests retina)"),
    "runtime/render/src/webgl_surface_backend.cpp":
        ("webgl", "runtime/render/CMakeLists.txt", "target_sources(canvas_runtime_render PRIVATE src/webgl_surface_backend.cpp)"),
    "sdk/native/src/metal_surface.mm":
        ("metal", "sdk/native/CMakeLists.txt", "target_sources(axiom_sdk_native_transport PRIVATE src/metal_surface.mm)"),
    "sdk/native/src/android_surface.cpp":
        ("android-surface", "sdk/native/CMakeLists.txt", "target_sources(axiom_sdk_native_transport PRIVATE src/android_surface.cpp)"),
    "sdk/react-native/windows/AxiomModule.h":
        ("rnw-module", "sdk/react-native/windows/AxiomPackageProvider.h", '#include "AxiomModule.h"'),
    "sdk/native/node/project-bundle.mjs":
        ("project", "packages/axiom-mcp/headless/owner.mjs", "from '../../../sdk/native/node/project-bundle.mjs'"),
    "runtime/interaction/src/selection_session.cpp":
        ("selection", "runtime/interaction/CMakeLists.txt", "src/selection_session.cpp"),
    "runtime/input/src/input_router.cpp":
        ("input", "runtime/input/CMakeLists.txt", "src/input_router.cpp"),
    "runtime/control/src/canvas_control_service.cpp":
        ("control", "runtime/control/CMakeLists.txt", "src/canvas_control_service.cpp"),
}
INTERACTION = {
    "gestures": ("gesture_arbiter", "multi_contact_coordinator", "viewport_constraints"),
    "transforms": ("transform_session", "transform_handle_drag", "eraser_session"),
}
for module, stems in INTERACTION.items():
    for stem in stems:
        for token in ("src/" + stem + ".cpp", "tests/" + stem + "_test.cpp"):
            PRIVATE["runtime/interaction/" + token] = (module, "runtime/interaction/CMakeLists.txt", token)

POLICY = Path(__file__).with_name("policy") / "targets.json"
EXECUTORS = frozenset({
    ".github/workflows/" + name + ".yml" for name in (
        "pr-gate", "p1-windows-native", "ci-native",
        "ci-sdk", "g0-platform-adapters", "g0-conformance", "g1-semantic-codec")
})
MODES = {"legacy", "compare", "enabled"}


def expand_tasks(tasks):
    ordered, active = [], set()

    def visit(task):
        if task not in TASKS or task in active:
            raise ValueError("unknown or cyclic build prerequisite: " + task)
        if task in ordered:
            return
        active.add(task)
        for dep in PREREQUISITES.get(task, ()):
            visit(dep)
        active.remove(task)
        ordered.append(task)

    for task in sorted(tasks):
        visit(task)
    return ordered


def propagate(provider):
    queue, visited, lanes, tasks, trace = [provider], set(), set(), set(), []
    while queue:
        node = queue.pop(0)
        if node in visited:
            continue
        visited.add(node)
        rule = CONSUMERS[node]
        lanes.update(rule.lanes.split())
        tasks.update(rule.tasks.split())
        for consumer in rule.consumers:
            trace.append(node + " -> " + consumer)
            queue.append(consumer)
    for task in expand_tasks(tasks):
        lanes.update(TASKS[task][1].split())
    return lanes, set(expand_tasks(tasks)), trace


def configuration():
    data = json.loads(POLICY.read_bytes())
    modes = data["modules"]
    if (data["version"] != 1 or set(modes) != {x[0] for x in PRIVATE.values()} | {"render"}
            or set(data["anchors"]) != {x[1] for x in PRIVATE.values()}
            or not all(re.fullmatch("[0-9a-f]{64}", a) for a in data["anchors"].values())
            or not set(modes.values()) <= MODES):
        raise ValueError("missing or invalid target rollout policy")
    for node in CONSUMERS:
        if not propagate(node)[0] <= classify.LANES:
            raise ValueError("unknown lane in " + node)
    return modes


def owner(path):
    if path == "packages/axiom-mcp/test/managed-web-races.test.mjs":
        return "web-races"
    if path in PRIVATE:
        return PRIVATE[path][0]
    if path in {"tools/ci/target_checks.py", "tools/ci/render_checks.cmake",
                "tools/ci/mac_schedule.py", "tools/ci/mac_report.mjs", "tools/ci/mac_consumers.py",
                "tools/ci/boundary_compile.py"}:
        return "executors"
    if path in {"docs/api/canvas_runtime_api_v1.h", "docs/api/canvas_runtime_api_v1.manifest.json"}:
        return "runtime-abi"
    if path == "runtime/input/tests/input_router_test.cpp":
        return "input"
    if path == "runtime/control/tests/canvas_control_service_test.cpp":
        return "control"
    if path in {"runtime/interaction/tests/selection_session_test.cpp",
                "runtime/interaction/tests/editor_history_test.cpp"}:
        return "selection"
    if path.startswith(("sdk/react-native/src/specs/", "sdk/react-native/native/")) or path in (
            "sdk/react-native/react-native.config.cjs", "sdk/react-native/package.json",
            "tools/release/native_package.py", "demos/react-native/prepare.py"):
        return "rn-spec"
    if path.startswith(("sdk/react-native/windows/", "sdk/react-native-windows/",
                        "demos/react-native/hosts/windows/")) or path == (
                            "demos/react-native/src/AxiomSelectionPopupNativeComponent.ts"):
        return "rnw-module"
    if path.startswith(("sdk/android/", "sdk/react-native/android/", "sdk/react-native-android/",
                        "demos/react-native/hosts/android/")):
        return "android-host"
    if path.startswith(("sdk/react-native/apple/", "sdk/react-native-ios/", "sdk/react-native-macos/",
                        "sdk/react-native/AxiomReactNative.podspec", "demos/react-native/hosts/ios/",
                        "demos/react-native/hosts/macos/")):
        return "rn-apple"
    if path.startswith(("sdk/native/include/", "sdk/native/exports.", "sdk/native/src/native_api.")):
        return "native"
    if path.startswith("sdk/windows/include/"):
        return "windows-abi"
    if path.startswith("sdk/api/") or path in {"sdk/web/axiom.d.mts", "sdk/web/axiom.mjs"}:
        return "public-js"
    if path.startswith(("sdk/native/src/metal_surface.", "sdk/native/tests/nearhub_apple_",
                        "verification/sdk_controller/apple_host_test.")):
        return "metal"
    if path.startswith("sdk/native/src/android_surface."):
        return "android-surface"
    if path.startswith(("sdk/native/src/windows_surface.", "runtime/platform/windows/")):
        return "graphics"
    if path.startswith(("sdk/native/node/", "verification/w6-project/",
                        "packages/axiom-mcp/headless/managed-web/")) or path in (
            "tools/axiom-cli/project.mjs", "packages/axiom-mcp/test/cli-project.test.mjs",
            "packages/axiom-mcp/headless/managed-web.mjs", "packages/axiom-mcp/test/managed-web.test.mjs",
            "verification/w9-agent-skills/project.test.mjs"):
        return "project"
    if path.startswith("packages/axiom-mcp/headless/owner."):
        return "owner"
    if path.startswith("packages/axiom-mcp/headless/"):
        return "headless"
    if path.startswith("tools/axiom-cli/"):
        return "cli"
    if path.startswith(("tools/command-contract/", "verification/command-contract/")):
        return "command-contract"
    if path.startswith(("schema/axiom/v1/proto/", "schema/axiom/v1/descriptor/",
                        "schema/axiom/v1/registry/", "schema/axiom/v1/toolchain/")):
        return "wire"
    if path.startswith("sdk/protocol/") or path == "tools/release/protocol_package.py":
        return "protocol-generated"
    if path.startswith("runtime/ink/") and path.endswith(".sksl"):
        return "shader"
    if path.startswith("runtime/interaction/include/"):
        return "selection-port"
    if path.startswith("runtime/input/include/"):
        return "input-port"
    if path.startswith("runtime/control/include/"):
        return "control-port"
    if path.startswith(("sdk/common/include/", "runtime/composition/include/",
                        "runtime/semantic/include/", "runtime/foundation/include/")):
        return "session"
    return None


def git(*args):
    return subprocess.check_output(["git", *args])


def eligibility(path, base, ancestor, head, merge):
    """Narrow modifications only. Adds, removals, moves and type changes keep the floor."""
    module, manifest, token = PRIVATE[path]
    for ref in set((base, ancestor, head, merge)):
        entries = git("ls-tree", "-z", ref, "--", path, manifest).split(b"\0")[:-1]
        if len(entries) != 2 or any(not row.startswith(b"100644 blob ") for row in entries):
            return "not an in-place modification of a regular target source"
    builds = {git("show", rev + ":" + manifest) for rev in (ancestor, head, base, merge)}
    anchor = json.loads(POLICY.read_bytes())["anchors"][manifest]
    if (len(builds) != 1 or token.encode() not in next(iter(builds))
            or hashlib.sha256(next(iter(builds))).hexdigest() != anchor):
        return "consumer or build declaration changed"
    if path in apple_targets.TOOLCHAINS:
        if not all(apple_targets.simple_toolchain(path, git("show", ref + ":" + path)) for ref in set((base, ancestor, head, merge))):
            return "unresolved change in Apple build graph"
        return ""
    if module in ("metal", "android-surface", "webgl"):
        condition = {"metal": b"if(APPLE)", "android-surface": b"if(ANDROID)",
                     "webgl": b"if(EMSCRIPTEN AND ("}[module]
        if condition not in next(iter(builds)).split(token.encode(), 1)[0]:
            return "missing platform condition"
    for a, b in {(ancestor, head), (base, merge)}:
        diff = git("diff", "--no-ext-diff", "--no-textconv", "-U0", a, b, "--", path)
        changed = b"\n".join(line[1:] for line in diff.split(b"\n@@", 1)[-1].splitlines()
                             if line.startswith((b"+", b"-")))
        if not changed or b"Binary files" in diff or re.search(
                rb"(?im)^\s*(?:#|@import|import\b)|TARGET_OS_|__IPHONE|__ENVIRONMENT_|__APPLE__|EMSCRIPTEN|_WIN32|__ANDROID__|extern\s+\"C\"", changed):
            return "new or unresolved compile, platform or export boundary"
        if module == "rnw-module" and re.search(
                rb"(?i)surface|render|d3d|dcomp|dxgi|draw|hwnd|swapchain|graphics|present|windowhost|ink_", changed):
            return "Windows graphics involvement cannot be excluded"
        if module == "project" and re.search(
                rb"(?i)export\b|import\b|AXMB|format|version|manifest|schema|compatib|checkpoint", changed):
            return "project compatibility or format changed"
    return ""


def resolve(path, original, refs, modes, allow_reductions, *, apple_enabled=True, frozen=False):
    if path.startswith(render_routes.ROOT):
        result = render_routes.route(git, path, original, refs, modes["render"], allow_reductions)
        if result:
            lanes, tasks, proof = result
            if "apple-runtime" in tasks and (not apple_enabled or not apple_targets.ordinary_sources(
                    git, refs, [dict(path=path, candidate=["apple"])])):
                tasks = tasks - {"apple-runtime"} | {"apple-build"}
                proof.update(tasks=sorted(tasks), decision="protected or unproven Apple compile inputs")
            for task in expand_tasks(tasks):
                lanes.update(TASKS[task][1].split())
            return lanes, set(expand_tasks(tasks)), proof
    node = owner(path)
    if frozen and node == "web-races":
        node = "project"  # previously exercised in the Mac project suite
    if node is None or set(original) == {"docs"}:
        return set(original), set(), {}
    lanes, tasks, edges = propagate(node)
    if node == "executors":
        for ref in set(refs):
            tasks.update(render_routes.registered(render_routes.manifest(git, ref)))
    why = "additive interface, test or consumer rule"
    mode = modes.get(node, "additive")
    if path in PRIVATE:
        if node in INTERACTION and "/src/" in path:
            lanes.add("web")
        why = eligibility(path, *refs)
        if not why and (not allow_reductions or mode == "legacy" or
                        (not apple_enabled and path in apple_targets.PRIVATE)):
            why = "conservative rollout or protected edit"
        if node == "project" and why:
            lanes.add("cli")
    if path in apple_targets.PRIVATE and (why or mode != "enabled"):
        # A protected edit must also keep the previous additive host obligations.
        previous = {"apple-host": "metal", "rn-ios": "rn-apple", "rn-macos": "rn-apple"}.get(node)
        if previous:
            old_lanes, old_tasks, old_edges = propagate(previous)
            lanes.update(old_lanes)
            tasks.update(old_tasks)
            edges.extend(old_edges)
    proof = dict(owner=node, edges=edges, tasks=sorted(tasks), rollout=mode,
                 evidence=PRIVATE[path][1:] if path in PRIVATE else (),
                 decision=why or "verified private implementation")
    if why:
        lanes.update(original)
    return lanes, tasks, proof


def groups(tasks):
    return sorted({TASKS[t][0] for t in expand_tasks(tasks)})


def combine(selected, tasks):
    # The Windows matrix leg stays independent. Apple consumers all use the
    # same desktop install, even alongside a single iOS or adapter lane.
    if "cli" in selected and selected & {"macos", "headless"}:
        tasks.add("cli-mac")
    if {"cli-mac", "project-cli"} & tasks:
        tasks.add("cli-posix")
    # A host, spec, public ABI or unclassified consumer in a mixed change
    # dominates the render-only link probe, regardless of path order.
    if "native-link" in tasks and "rn" in selected:
        tasks.add("rnw-link")
    mac_consumers.complete(tasks, selected)
    return validate(sorted(tasks), selected)


def validate(tasks, selected):
    if not isinstance(tasks, list) or not all(isinstance(t, str) for t in tasks):
        raise ValueError("invalid target list")
    if ("g5-linux" in tasks) != ("g5-windows" in tasks):
        raise ValueError("incomplete G5 platform selection")
    ordered = expand_tasks(tasks)
    if len(set(tasks)) != len(tasks) or set(tasks) != set(ordered):
        raise ValueError("incomplete or duplicate target tasks")
    for task in ordered:
        if not set(TASKS[task][1].split()) <= set(selected):
            raise ValueError("unscheduled prerequisite for " + task)
    if bool({"cli-mac", "project-cli"} & set(tasks)) != ("cli-posix" in tasks):
        raise ValueError("missing or unrequested Linux CLI check")
    if "cli-mac" in tasks and not ({"macos", "headless"} & set(selected)):
        raise ValueError("missing shared macOS install for CLI")
    if "native-link" in tasks and "rn" in selected and "rnw-link" not in tasks:
        raise ValueError("missing RNW host for mixed change")
    mac_consumers.validate(tasks, selected)
    return ordered


def digest():
    return hashlib.sha256(Path(__file__).read_bytes() + Path(render_routes.__file__).read_bytes() +
                          Path(apple_targets.__file__).read_bytes() + Path(mac_consumers.__file__).read_bytes() +
                          POLICY.read_bytes()).hexdigest()


def subset(executor, tasks):
    return sorted(t for t in tasks if TASKS[t][0] == executor)


def identity(env):
    revision = git("rev-parse", "HEAD").decode().strip()
    if (revision != env["GITHUB_SHA"] or not all(re.fullmatch(r"[1-9]\d*", env[key])
            for key in ("GITHUB_RUN_ID", "GITHUB_RUN_ATTEMPT"))):
        raise ValueError("unexpected PR checkout")
    return {"run": env["GITHUB_RUN_ID"], "attempt": int(env["GITHUB_RUN_ATTEMPT"]),
            "merge": revision, "tree": git("rev-parse", "HEAD^{tree}").decode().strip()}


def emit(name, value, env):
    with open(env["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
        print(name + "=" + json.dumps(value, separators=(",", ":")), file=output)


# Source-only build checks without live MCP, listening sockets or signing.
LOCAL_MAC = {"apple-build", "apple-runtime", "apple-host", "metal", "ink-work", *render_routes.TESTS}


def bundle_roles(plan):
    tasks = subset("mac", plan["targets"])
    if plan["mac"] == "headless":
        if not set(tasks) <= LOCAL_MAC | mac_consumers.ALL or "macos-arm64" not in plan.get("apple_targets", []):
            return []
        mac_consumers.validate(tasks, plan["selected"])
    elif not set(tasks) <= LOCAL_MAC:
        return []
    roles = list(plan["apple_targets"])
    if "mac_host" in plan["selected"]:
        roles.append("mac_host")
    # Keep the entire identity visible in the Actions job name.
    return sorted(roles + tasks) if roles and len(",".join(roles + tasks)) <= 175 else []


def emit_plan(plan, env):
    source = identity(env)
    if source["tree"] != plan["tree"] or source["merge"] != plan["merge"]:
        raise ValueError("plan for a different checkout")
    tasks = plan["targets"]
    if (tasks != validate(tasks, plan["selected"]) or groups(tasks) != plan["groups"]
            or plan["execution"] != {t: list(TASKS[t]) for t in tasks}
            or plan["target_policy"] != digest()):
        raise ValueError("invalid task graph or unreviewed policy")
    roles = apple_targets.validate(plan["apple_targets"], plan["selected"], plan["simulator"], tasks)
    emit("bundle_roles", bundle_roles(plan), env)
    emit("apple_targets", roles, env)
    emit("targets", tasks, env)
    emit("groups", groups(tasks), env)
    emit("plan", dict(source, selected=plan["selected"], tasks=tasks, policy=digest(),
                      simulator=plan["simulator"], mac=plan["mac"], apple_targets=roles), env)


def check_receipts(selection, needs, source):
    outputs = needs["classify"]["outputs"]
    plan = json.loads(outputs["plan"])
    tasks = json.loads(outputs["targets"])
    roles = apple_targets.validate(plan["apple_targets"], selection, plan["simulator"], tasks)
    if not (roles == json.loads(outputs["apple_targets"])
            and plan["selected"] == selection == json.loads(outputs["selected"])
            and plan["policy"] == digest() and plan["tasks"] == validate(tasks, selection) == tasks
            and groups(tasks) == json.loads(outputs["groups"])
            and classify.mac_mode(selection) == plan["mac"] == outputs["mac"]
            and type(plan["simulator"]) is bool and json.dumps(plan["simulator"]) == outputs["simulator"]):
        raise ValueError("invalid classification receipt")

    def attempt(receipt):
        if (any(receipt[k] != source[k] for k in ("run", "merge", "tree"))
                or type(receipt["attempt"]) is not int or not 1 <= receipt["attempt"] <= source["attempt"]):
            raise ValueError("stale or unrelated job evidence")
        return receipt["attempt"]

    for group in groups(tasks):
        job = ("headless" if "headless" in selection else "mac_bundle") if group == "mac" else group
        result = needs[job]
        proof = json.loads(result["outputs"]["target_proof"])
        if group == "mac" and "parent" in proof:
            # Preserve the actual child identity. Never rewrite an attempt.
            bundle = json.loads(result["outputs"]["evidence"])
            if (outputs.get("local_bundle") != "true" or job not in ("mac_bundle", "headless")
                    or bundle["roles"] != bundle_roles(dict(plan, targets=tasks))
                    or proof != dict(run=str(bundle["child"]), parent=int(source["run"]),
                                     merge=source["merge"], tree=source["tree"], attempt=1,
                                     executor="mac", passed=subset("mac", tasks))
                    or source["attempt"] != 1 or result["result"] != "success"):
                raise ValueError("unrelated local target receipt")
            continue
        if (result["result"] != "success" or proof["executor"] != group
                or attempt(proof) < attempt(plan)
                or proof["passed"] != subset(group, tasks)):
            raise ValueError("missing or inconsistent evidence from " + group)
    attempt(plan)
