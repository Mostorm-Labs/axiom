"""Headless consumers selected by the trusted PR planner, never release."""
import re


MCP = "packages/axiom-mcp/"
W5 = "verification/w5-headless/"
W6 = "verification/w6-project/"
# File and minimum real test count. Extra W5 and W12 files are always included.
SUITES = {
    "w5-controller": (W5 + "controller.test.mjs", 3),
    "w5-owner": (W5 + "owner.test.mjs", 4),
    "w5-gateway": (MCP + "test/headless-gateway.test.mjs", 1),
    "w5-grants": (MCP + "test/headless-multiboard.test.mjs", 1),
    "w5-service": (MCP + "test/headless-service.test.mjs", 1),
    "w6-project": (MCP + "test/headless-project.test.mjs", 1),
    "w6-native": (W6 + "native-roundtrip.test.mjs", 4),
    "w6-write": (W6 + "managed-write.mjs", 1),
    "w6-recovery": (W6 + "managed-recovery.mjs", 5),
}
BROWSER = "w5-browser"
ALL = frozenset(SUITES) | {BROWSER}
# W5 owner, gateway and the service exercise exportImage/live_screenshot.
# W6 write and native roundtrip both compare reopened pixels.
PIXELS = ALL - {"w5-grants", "w6-recovery"}
SESSION = {"w5-gateway", "w5-grants", "w5-service", "w6-project", BROWSER}
STORE = {"w5-owner", "w6-project", "w6-native", "w6-write", "w6-recovery"}
AGENT = MCP + "headless/agent.mjs"
SERVICE = MCP + "headless/service.mjs"
PROJECT = "tools/axiom-cli/project.mjs"
MANAGED = {MCP + "headless/managed-web" + name for name in (".mjs", "/app.mjs", "/style.css", "/index.html")}
GATEWAY = {MCP + "src/" + name + ".ts" for name in ("gateway", "live", "live-mcp", "live-rpc", "live-stdio")}
SERVER = {"demos/web/serve.py", "verification/sdk_js/test_server.py"}
CONTRACT = {MCP + name for name in ("package.json", "package-lock.json", "tsconfig.json", "src/server.ts")}
PRIVATE = MANAGED | GATEWAY | SERVER | {AGENT, SERVICE, PROJECT}


def local_edit(git, refs, path):
    base, ancestor, head, merge = refs
    for ref in set(refs):
        if not git("ls-tree", ref, "--", path).startswith(b"100644 blob "):
            return False
    for before, after in {(ancestor, head), (base, merge)}:
        diff = git("diff", "--no-ext-diff", "--no-textconv", "-U0", before, after, "--", path)
        if b"\n@@" not in diff or re.search(
                rb"(?im)^[-+].*\b(?:import|require|export|fetch|schema|protocol|version|spawn|execFile|"
                rb"checkpoint|manifest|AXMB|interface|declare|process\.env)\b", diff.split(b"\n@@", 1)[-1]):
            return False
    return True


def route(git, refs, item, checks, tasks, enabled):
    """Return a per-input contribution. The caller unions tasks across all inputs."""
    path = item["path"]
    rule = item.get("target_rule", {})
    # Integration through dist/gateway and the project helper is invisible to
    # the generic package classifier. The CLI inspector is used by managed-web.
    if path in GATEWAY | CONTRACT | {AGENT, SERVICE}:
        checks.update(("headless", "mcp", "web"))
    if path in GATEWAY | {AGENT}:
        # managed-web.test also reconnects the MCP agent and reads the
        # managed board through the real gateway after the browser returns.
        tasks.add("managed-session")
    if path in CONTRACT | {SERVICE}:
        tasks.update(("project-cli", "project-roundtrip", "project-node"))
    if path in CONTRACT:
        checks.add("cli")
    if "headless" not in checks:
        return set()
    suites, why = ALL, "full installed consumers"
    if (enabled and rule.get("rollout") == "enabled"
            and rule.get("decision") == "private render input; verify native and Web graphics consumers"
            and path.endswith(".cpp")):
        suites, why = PIXELS, "render, screenshot and reopen pixels"
    elif enabled and path in PRIVATE and local_edit(git, refs, path):
        if path in GATEWAY or path == AGENT:
            suites, why = SESSION, "gateway, per-board grants, service and browser handoff"
        elif path in SERVER:
            suites, why = {"w5-controller", BROWSER}, "installed Darwin server and browser handoff"
        elif path in MANAGED | {PROJECT, SERVICE}:
            # Keep both recovery and the real CLI branch of managed-web.test.
            # Generic browser file import/demo do not consume either implementation.
            tasks.discard("project-roundtrip")
            tasks.update(("managed-web", "project-cli", "project-node"))
            suites, why = STORE | {"w5-service", BROWSER}, "managed save, recovery, CLI inspector and Chrome"
            if path == SERVICE:
                suites = suites | SESSION
    item["mac_consumers"] = dict(checks=sorted(suites), reason=why)
    return set(suites)


def complete(tasks, selected):
    # Covers aggregate decisions such as a shared installed-server producer
    # and pre-split floors with no explicit suite list.
    if "headless" in selected and not tasks & ALL:
        tasks.update(ALL)


def validate(tasks, selected):
    chosen = set(tasks) & ALL
    if bool(chosen & SUITES.keys()) != ("headless" in selected) or (chosen and BROWSER not in chosen):
        raise ValueError("missing installed browser or native suite")
    if "w6-recovery" in tasks and "w6-write" not in tasks:
        raise ValueError("Recovery requires the managed writer")
    if "managed-web" in tasks and "project-cli" not in tasks:
        raise ValueError("managed Web requires a real CLI")
    return sorted(chosen)
