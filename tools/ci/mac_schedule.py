"""One foreground join for installed Headless consumers and the iOS build chain."""
from collections import deque
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import time
import zipfile

from tools.ci import apple_targets, mac_consumers, targets, web_receipt

OUT = Path("out")
WEB = Path("packages/axiom-mcp/node_modules/@mostorm/axiom")
ARCHIVE = OUT / "mcp-sdk/axiom-sdk-js.zip"
NATIVE = OUT / "headless-sdk"
SAMPLE = Path("verification/w6-project/fixtures/axis-web.axiom")
REPORT = OUT / "mac-schedule.json"
IOS = {"device": apple_targets.DEVICE, "simulator": apple_targets.SIM}
BROWSER = "packages/axiom-mcp/test/headless-browser.test.mjs"


def check(value, message):
    if not value:
        raise ValueError(message)


def digest(file):
    with file.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def seal(directory):
    check(not directory.is_symlink() and (directory / "lib/axiom.framework/axiom").is_file(),
          "Missing signed framework")
    files = {}
    for path in directory.rglob("*"):
        if path.is_symlink():
            check(path.resolve(strict=True).is_relative_to(directory.resolve()), "Foreign framework link")
        if path.is_file():
            files[str(path.relative_to(directory))] = digest(path)
    return hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest()


def installed(env, source):
    proof = f"{source['run']}:{source['merge']}:{source['attempt']}"
    check(env["NATIVE_PROOF"] == proof and env["NATIVE_SEAL"] == seal(NATIVE),
          "Signed consumer differs from this attempt")
    receipt = env["WEB_RECEIPT"]
    web_receipt.verify(ARCHIVE, receipt, source["run"], source["merge"], source["attempt"])
    with zipfile.ZipFile(ARCHIVE) as archive:
        manifest = archive.read("manifest.json")
    metadata = json.loads(manifest)
    check(metadata["source_revision"] == source["merge"] and metadata["kind"] == "js-sdk"
          and (WEB / "manifest.json").read_bytes() == manifest, "Wrong installed Web package")
    files = {p.relative_to(WEB).as_posix(): digest(p) for p in WEB.rglob("*")
             if p.is_file() and p != WEB / "manifest.json"}
    check(not WEB.is_symlink() and not any(p.is_symlink() for p in WEB.rglob("*"))
          and "axiom.wasm" in files and files == metadata["files"], "Installed Web inputs changed")
    check(SAMPLE.is_file() and SAMPLE.stat().st_size, "Missing native project sample")
    return {"web": receipt, "native": env["NATIVE_SEAL"]}


def suites(tasks):
    paths = {file: minimum for task, (file, minimum) in mac_consumers.SUITES.items() if task in tasks}
    if paths:
        known = {file for file, _ in mac_consumers.SUITES.values()}
        for directory in ("verification/w5-headless", "verification/w12-sessions"):
            for file in Path(directory).glob("*.test.mjs"):
                if file.as_posix() not in known:
                    paths[file.as_posix()] = 1
    return paths


def check_tap(tap, minimum):
    for key in ("pass", "fail", "skipped", "cancelled", "todo"):
        value, = re.findall(rf"^# {key} ([0-9]+)$", tap, re.M)
        check(int(value) >= minimum if key == "pass" else not int(value), "Incomplete Headless TAP")
    return int(re.search(r"^# pass ([0-9]+)$", tap, re.M)[1])


def counts(role, paths):
    total = check_tap((OUT / (role + ".tap")).read_text(), sum(paths.values()))
    observed = json.loads((OUT / (role + ".counts")).read_text())
    check(observed.keys() == paths.keys() and all(type(observed[p]) is int and observed[p] >= n
          for p, n in paths.items()) and sum(observed.values()) == total, "Wrong Headless test files")
    return observed


def budget(cores, memory_gib, mode):
    check(mode in ("auto", "serial"), "Unknown hosted Mac execution policy")
    # Reserve capacity for Node and the native worker. At most one Ninja graph
    # and one capped Node run. Browser and other compilers follow the join.
    if mode == "serial" or cores < 3 or memory_gib < 7:
        return False, 6, max(1, min(3, cores - 1))
    if cores >= 8 and memory_gib >= 14:
        return True, 6, 3
    return True, min(4, cores - 1), 2


def stop(processes):
    # The group may outlive its leader (Node -> MCP service -> Python host).
    failures = []

    def send(proc, sig):
        proc.poll()  # Reap an exited group leader before signalling remaining members.
        try:
            os.killpg(proc.pid, sig)
            return True
        except ProcessLookupError:
            return
        except PermissionError:
            # Darwin may return EPERM for a just-exited group of zombies.
            # A live member still blocks success. Never strand the other chain.
            members = subprocess.check_output(["ps", "-axo", "pgid=,stat="], text=True)
            if any(gid == str(proc.pid) and "Z" not in status
                   for gid, status in (line.split() for line in members.splitlines())):
                failures.append(proc.pid)
    live = [p for p in processes if send(p, signal.SIGTERM)]
    deadline = time.monotonic() + 2
    for proc in live:
        try:
            proc.wait(timeout=max(0, deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            pass
        send(proc, signal.SIGKILL)
    for proc in processes:
        proc.wait(timeout=3)
    if failures:
        raise RuntimeError("Could not terminate hosted Mac group")


def supervise(chains, parallel, timeout=5400):
    """Each entry is a fixed argv + environment overrides. No background Actions steps."""
    queues = [deque(q) for q in chains if q]
    check(queues, "Empty Mac schedule")
    failures = []
    active, elapsed, signals = {}, {}, []
    previous = {}

    def cancel(number, frame):
        signals.append(number)

    with tempfile.TemporaryDirectory(prefix="pr-mac-") as temp:
        try:
            for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
                previous[sig] = signal.signal(sig, cancel)
            while any(queues) or active:
                if signals:
                    raise InterruptedError("Hosted Mac step cancelled")
                for slot in list(active):
                    role, proc, start = active[slot]
                    expired = time.monotonic() - start >= timeout
                    if proc.poll() is None and not expired:
                        continue
                    stop([proc])
                    if expired or proc.returncode:
                        failures.append(TimeoutError(role) if expired else
                                        subprocess.CalledProcessError(proc.returncode, proc.args))
                        print("Mac failed", role, failures[-1], flush=True)
                        queues[slot].clear()
                        del active[slot]
                        continue
                    elapsed[role] = round(time.monotonic() - start, 2)
                    print("Mac completed", role, elapsed[role], "seconds", flush=True)
                    del active[slot]
                for slot, queue in enumerate(queues):
                    if queue and slot not in active and not signals and (parallel or not active):
                        role, argv, overrides = queue.popleft()
                        local = Path(temp) / role
                        local.mkdir()
                        env = dict(os.environ, TMPDIR=str(local), TEMP=str(local), TMP=str(local))
                        for name in ("GITHUB_OUTPUT", "GITHUB_STEP_SUMMARY", "GITHUB_PATH",
                                     "GITHUB_ENV", "GH_TOKEN", "GITHUB_TOKEN"):
                            env.pop(name, None)
                        print("Mac starting", role, flush=True)
                        proc = subprocess.Popen(argv, env={**env, **overrides}, start_new_session=True)
                        active[slot] = role, proc, time.monotonic()
                if active:
                    time.sleep(.1)
            if signals:
                raise InterruptedError("Hosted Mac step cancelled")
            if failures:
                raise failures[0]
        finally:
            try:
                stop([proc for _, proc, _ in active.values()])
            finally:
                for sig, handler in previous.items():
                    signal.signal(sig, handler)
    return elapsed


def tests(role, paths, concurrency, source):
    sdk = str(NATIVE.resolve())
    env = dict(AXIOM_W5_NATIVE_SDK=sdk, AXIOM_W6_NATIVE_SDK=sdk,
               AXIOM_W6_PROJECT_SAMPLE=str(SAMPLE.resolve()), AXIOM_W5_WEB_SDK=str(WEB.resolve()),
               AXIOM_W5_PR_NATIVE_REVISION=source["merge"])
    return role, ["node", "--test", "--test-concurrency=" + str(concurrency),
                  "--test-reporter=tap", "--test-reporter-destination=" + str(OUT / (role + ".tap")),
                  "--test-reporter=./tools/ci/mac_report.mjs",
                  "--test-reporter-destination=" + str(OUT / (role + ".counts")), *sorted(paths)], env


def pending(devices, chosen, early):
    prebuilt = bool(chosen) and set(devices) == set(IOS)
    check(early == ("success" if prebuilt else "skipped"), "Unexpected early device outcome")
    return [d for d in devices if d != "device" or not prebuilt]


def ios_command(role, cap):
    return role, [sys.executable, "tools/ci/verify_native_sdk.py", IOS[role]], cap


def plan(env):
    tasks = json.loads(env["PR_TARGETS"])
    selected = json.loads(env["SELECTION"])
    targets.validate(tasks, selected)
    roles = apple_targets.validate(json.loads(env["APPLE_TARGETS"]), selected,
                                   json.loads(env["SIMULATOR"]), tasks)
    source = targets.identity(env)
    chosen = mac_consumers.validate(tasks, selected)
    devices = [name for name, target in IOS.items() if target in roles]
    check(devices or chosen, "Empty Mac schedule")
    pending(devices, chosen, env["EARLY_DEVICE"])
    inputs = installed(env, source) if chosen else {}
    return dict(source=source, devices=devices, suites=chosen, inputs=inputs)


def evidence(schedule):
    result = {}
    for name in schedule["devices"]:
        target = IOS[name]
        file = OUT / f"ci-native-evidence-{target}.json"
        data = json.loads(file.read_text())
        identity = schedule["source"]
        check(data["target"] == target and data["source_revision"] == identity["merge"]
              and data["tree"] == identity["tree"] and data["run_id"] == identity["run"]
              and data["run_attempt"] == str(identity["attempt"]), "Stale iOS result")
        result[name] = digest(file)
    if schedule["suites"]:
        result["headless"] = counts("headless", suites(schedule["suites"]))
        result["browser"] = counts("browser", {BROWSER: 1})
    return result


def run(env):
    OUT.mkdir(exist_ok=True)
    schedule = plan(env)
    check(not REPORT.exists(), "Refusing to reuse a Mac schedule")
    parallel, jobs, concurrency = budget(os.cpu_count() or 1,
        int(subprocess.check_output(["sysctl", "-n", "hw.memsize"])) // (1024 ** 3), env["MAC_EXECUTION"])
    paths = suites(schedule["suites"])
    todo = pending(schedule["devices"], paths, env["EARLY_DEVICE"])
    overlap = bool(parallel and paths and todo)
    cap = {"AXIOM_PR_IOS_JOBS": str(jobs)} if overlap else {}
    ios = [ios_command(name, cap) for name in todo]
    native = [tests("headless", paths, concurrency, schedule["source"])] if paths else []
    for role in ("headless", "browser"):
        for extension in (".tap", ".counts"):
            check(not (OUT / (role + extension)).exists(), "Stale Mac test output")
    try:
        seconds = supervise([ios, native], overlap)
        if native:
            counts("headless", paths)
            seconds.update(supervise([[tests("browser", {BROWSER: 1}, 1, schedule["source"])]], False))
    except (subprocess.SubprocessError, TimeoutError, InterruptedError):
        from tools.ci.target_checks import node_failure
        for name in ("headless", "browser"):
            tap = OUT / (name + ".tap")
            if tap.is_file():
                print(name, node_failure(tap.read_text(errors="replace")), flush=True)
        raise
    observed = evidence(schedule)
    early = set(schedule["devices"]) - set(todo)
    check(set(seconds) == set(observed) - early, "Missing scheduled task")
    with REPORT.open("x") as f:
        json.dump(dict(plan=schedule, results=observed), f)
    print("Mac completed", json.dumps(observed, sort_keys=True))
    with open(env["GITHUB_STEP_SUMMARY"], "a") as output:
        print("### Hosted Mac\n", "Overlap" if overlap else "Serial", "· iOS jobs",
              jobs if overlap else 6, "· Node concurrency", concurrency,
              "\n\nStep | Seconds\n---|---", file=output)
        if early:
            print("device | separate pre-Web step", file=output)
        for role, elapsed in seconds.items():
            print(role, "|", elapsed, file=output)


def verify_schedule(env):
    expected = plan(env)
    results = evidence(expected)
    check(json.loads(REPORT.read_text()) == dict(plan=expected, results=results), "Wrong Mac schedule receipt")
    return expected["suites"], set(results)


def verify(role, env):
    chosen, completed = verify_schedule(env)
    check(role in completed, "Unselected Mac step")
    return chosen


if __name__ == "__main__":
    if len(sys.argv) == 1:
        run(os.environ)
    elif sys.argv[1:] == ["prebuild"]:
        supervise([[ios_command("device", {})]], False)
    else:
        verify(sys.argv[1], os.environ)
