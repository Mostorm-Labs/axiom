"""Bounded foreground SDK and installed-consumer waves on a single hosted Mac."""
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

from tools.ci import apple_targets, mac_consumers, pr_mac, targets, web_receipt

OUT = Path("out")
WEB = Path("packages/axiom-mcp/node_modules/@mostorm/axiom")
ARCHIVE = OUT / "mcp-sdk/axiom-sdk-js.zip"
NATIVE = OUT / "headless-sdk"
SAMPLE = Path("verification/w6-project/fixtures/axis-web.axiom")
REPORT = OUT / "mac-schedule.json"
IOS = {role: sdk for role, sdk in pr_mac.TARGETS.items() if sdk in apple_targets.IOS}
MODES = ("auto", "serial", "single-sdk", "dual-sdk")
PAIRS = (("native", "device"), ("native", "simulator"), ("device", "simulator"))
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


def installed(env, source, *, producer=None):
    proof = f"{source['run']}:{source['merge']}:{source['attempt']}"
    check(env["NATIVE_PROOF"] == proof and env["NATIVE_SEAL"] == seal(NATIVE),
          "Signed consumer differs from this attempt")
    receipt = env["WEB_RECEIPT"]
    web_receipt.verify(ARCHIVE, receipt, producer or source["run"], source["merge"], source["attempt"])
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
    check(mode in MODES, "Unknown hosted Mac execution policy")
    # This second wave has at most one Ninja graph and one capped Node run.
    if mode == "serial" or cores < 3 or memory_gib < 7:
        return False, 6, max(1, min(3, cores - 1))
    if cores >= 8 and memory_gib >= 14:
        return True, 6, 3
    return True, min(4, cores - 1), 2


def signal_sessions(processes, sig):
    # Ninja creates a process group per build edge. The fresh session is
    # ours even after an intermediate shell (or the group leader) exits.
    owned = {proc.pid for proc in processes}
    if not owned:
        return False
    rows = subprocess.check_output(["ps", "-axo", "pid=,pgid=,stat="], text=True)
    groups = set()
    for row in rows.splitlines():
        pid, group, state = row.split()
        if "Z" in state or group in groups:
            continue
        try:
            if os.getsid(int(pid)) in owned and os.getpgid(int(pid)) == int(group) > 0:
                groups.add(group)
                os.killpg(int(group), sig)
        except ProcessLookupError:
            pass
        except PermissionError:
            # Darwin can report EPERM for an exiting group. A live member
            # still blocks success at the final check.
            continue
    return bool(groups)


def signal_test_groups(processes, sig):
    # Reviewed Node tests and their non-detached workers share the PGID
    # created by start_new_session. Never enumerate other sandbox users.
    found = False
    for proc in processes:
        try:
            os.killpg(proc.pid, sig)
            found = True
        except ProcessLookupError:
            continue
    return found


def stop(processes, send=signal_sessions):
    if not processes:
        return
    for proc in processes:
        proc.poll()
    if send(processes, signal.SIGTERM):
        deadline = time.monotonic() + 2
        for proc in processes:
            try:
                proc.wait(timeout=max(0, deadline - time.monotonic()))
            except subprocess.TimeoutExpired:
                pass
        send(processes, signal.SIGKILL)
    for proc in processes:
        proc.wait(timeout=3)
    deadline = time.monotonic() + 2
    while send(processes, signal.SIGKILL):
        if time.monotonic() >= deadline:
            raise RuntimeError("Could not terminate hosted Mac session")
        time.sleep(.05)


def sample_memory(processes):
    """Diagnostic only. Count descendants even in Ninja's separate process groups."""
    rows = subprocess.check_output(["ps", "-axo", "pid=,ppid=,rss="], text=True, timeout=2)
    table = [tuple(map(int, row.split())) for row in rows.splitlines()]
    owned = {proc.pid for proc in processes}
    while children := {pid for pid, parent, _ in table if parent in owned} - owned:
        owned.update(children)
    return sum(rss for pid, _, rss in table if pid in owned) / 1024


def compiler_peak(role):
    # Each SDK starts with a fresh Ninja log. Exclude generators and copies.
    log = OUT / ("ci-native-build-" + pr_mac.TARGETS[role]) / ".ninja_log"
    events = []
    for row in log.read_text().splitlines()[1:]:
        start, end, _, path, _ = row.split("\t")
        if path.endswith((".o", ".pch", ".a", "/axiom.framework/axiom")) and int(start) < int(end):
            events.extend([(int(start), 1), (int(end), -1)])
    live = peak = 0
    for _, change in sorted(events):
        live += change
        peak = max(live, peak)
    return peak


def started(role):
    # A launch marker only prevents a diagnostic retry. It never proves success.
    return OUT / ("mac-started-" + IOS[role])


def supervise(chains, parallel, timeout=5400, *, reviewed_tests=False):
    """Each entry is a fixed argv + environment overrides. No background Actions steps."""
    queues = [deque(q) for q in chains if q]
    check(queues, "Empty Mac schedule")
    failures = []
    active, elapsed, signals = {}, {}, []
    previous = {}
    if reviewed_tests:
        check(not parallel and len(queues) == len(queues[0]) == 1 and
              queues[0][0][0] in ("headless", "browser") and queues[0][0][1][:2] == ["node", "--test"],
              "Only isolated Node tests may use group cleanup")

    def cleanup(processes):
        if reviewed_tests:
            stop(processes, signal_test_groups)
        else:
            stop(processes)

    measure = not reviewed_tests and sys.platform == "darwin" and any(role in pr_mac.TARGETS for q in queues for role, _, _ in q)
    sample_at = peak = 0

    def cancel(number, frame):
        signals.append(number)

    primary = None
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
                    if expired or proc.returncode:
                        failures.append(TimeoutError(role) if expired else
                                        subprocess.CalledProcessError(proc.returncode, proc.args))
                        print("Mac failed", role, failures[-1], flush=True)
                        # A reviewed test owns the only chain. Reap it in finally
                        # after recording its result, even if cleanup itself fails.
                        if reviewed_tests:
                            raise failures[-1]
                        cleanup([proc])
                        queues[slot].clear()
                        del active[slot]
                        continue
                    cleanup([proc])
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
                        if role in IOS:
                            OUT.mkdir(exist_ok=True)
                            started(role).touch(exist_ok=False)
                        print("Mac starting", role, flush=True)
                        proc = subprocess.Popen(argv, env={**env, **overrides}, start_new_session=True)
                        active[slot] = role, proc, time.monotonic()
                if active:
                    if measure and time.monotonic() >= sample_at:
                        try:
                            peak = max(peak, sample_memory(proc for _, proc, _ in active.values()))
                            sample_at = time.monotonic() + 3
                        except (OSError, ValueError, subprocess.SubprocessError):
                            measure = False
                    time.sleep(.1)
        except BaseException as error:
            primary = error
            raise
        finally:
            try:
                cleanup([proc for _, proc, _ in active.values()])
            except Exception as cleanup_error:
                if reviewed_tests and primary is not None:
                    raise primary from cleanup_error
                raise
            finally:
                for sig, handler in previous.items():
                    signal.signal(sig, handler)
    if signals:
        raise InterruptedError("Hosted Mac step cancelled")
    if failures:
        raise failures[0]
    if measure:
        print("Apple wave", list(elapsed), "sampled process-tree peak MiB", round(peak, 1), flush=True)
    for role in elapsed.keys() & pr_mac.TARGETS.keys():
        try:
            print("Apple SDK", role, "Ninja compile/link peak", compiler_peak(role), flush=True)
        except (OSError, ValueError):
            print("Apple SDK", role, "Ninja timing unavailable", flush=True)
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


def resources():
    def value(name):
        try:
            return int(subprocess.check_output(["sysctl", "-n", name], stderr=subprocess.DEVNULL, timeout=5))
        except (OSError, subprocess.SubprocessError, ValueError):
            return 0
    return os.cpu_count() or 1, value("hw.memsize") / (1024 ** 3), value("kern.memorystatus_vm_pressure_level")


def sdk_policy(cores, memory_gib, pressure, mode):
    check(mode in MODES, "Unknown hosted Mac execution policy")
    # The standard macos-15 budget is specified in decimal GB. Keep the
    # existing GiB thresholds for the Node wave and for two compiler pools.
    if mode in ("serial", "single-sdk") or pressure != 1 or cores < 3 or memory_gib * 1024**3 < 7_000_000_000:
        return "single"
    # Two pools did not consistently beat one at an equal total slot count.
    if mode == "dual-sdk" and cores >= 10 and memory_gib >= 16:
        return "dual"
    return "staged"


def sdk_command(role, cap):
    return role, [sys.executable, "tools/ci/verify_native_sdk.py", pr_mac.TARGETS[role]], cap


def prepare(roles, part):
    # One online resolver at a time owns the shared host tools. Each Skia install
    # and target runtime has its own destination. This never touches core.
    from tools.release.build_native_sdk import TARGETS, resolve_skia
    check(tuple(roles) in PAIRS and part in ("first", "next", "both"), "Invalid SDK preparation")
    for role in {"first": roles[:1], "next": roles[1:], "both": roles}[part]:
        semantic, skia = TARGETS[pr_mac.TARGETS[role]]
        subprocess.run([sys.executable, "tools/setup_build_environment.py", "--semantic",
                        "--target", semantic, "--status"], check=True)
        resolve_skia(skia, offline=False)


def prepare_command(roles, part):
    return "inputs-" + part, [sys.executable, "-m", "tools.ci.mac_schedule", "prepare", part, *roles], {}


def pair(roles, env):
    check(tuple(roles) in PAIRS, "Invalid SDK pair")
    mode = env["MAC_EXECUTION"]
    host = resources()
    policy = sdk_policy(*host, mode)
    print("Apple SDKs", roles, "cores/GiB/pressure", host, "policy", policy, flush=True)
    if policy == "single":
        return {}
    start = time.monotonic()
    # Only this process may update the three pinned core checkouts. --status
    # implies a Semantic resolution, so leave it to the other worker.
    core = ("core", [sys.executable, "tools/setup_build_environment.py", "--core"], {})
    setup = prepare_command(roles, "both" if policy == "dual" else "first")
    inputs = supervise([[core], [setup]], True)
    check(set(inputs) == {"core", setup[0]}, "Incomplete SDK preparation")
    if sdk_policy(*resources(), mode) != policy:
        print("Apple SDKs returning to single-graph scheduling after preparation", flush=True)
        return {}
    if policy == "dual":
        cap = {"AXIOM_PR_PAIR_JOBS": "4"}
        seconds = supervise([[sdk_command(role, cap)] for role in roles], True)
    else:
        # One normal compiler graph at a time. Only the companion's locked
        # inputs can overlap it. Join both before even starting its CMake.
        first, second = roles
        ready = {"AXIOM_PR_SDK_PREPARED": "1"}
        wave = supervise([[sdk_command(first, ready)], [prepare_command(roles, "next")]], True)
        check(set(wave) == {first, "inputs-next"}, "Incomplete first SDK or companion inputs")
        inputs = {**inputs, "inputs-next": wave["inputs-next"]}
        last = supervise([[sdk_command(second, ready)]], False)
        check(set(last) == {second}, "Incomplete companion SDK")
        seconds = {first: wave[first], **last}
    check(set(seconds) == set(roles), "Incomplete SDK pair")
    if "native" not in roles:
        pr_mac.verify_files(OUT, None, roles, env, targets.identity(env)["tree"])
    with open(env["GITHUB_STEP_SUMMARY"], "a") as output:
        print("### Apple SDK pair\n", policy, "· cores/GiB/pressure", host,
              "· compiler slots", "4+4" if policy == "dual" else "6 sequential",
              "· wall seconds", round(time.monotonic() - start, 2),
              "· inputs", inputs, "· SDKs", seconds, file=output)
    return seconds


def selection(env):
    tasks = json.loads(env["PR_TARGETS"])
    selected = json.loads(env["SELECTION"])
    targets.validate(tasks, selected)
    roles = apple_targets.validate(json.loads(env["APPLE_TARGETS"]), selected,
                                   json.loads(env["SIMULATOR"]), tasks)
    chosen = mac_consumers.validate(tasks, selected)
    devices = [name for name, target in IOS.items() if target in roles]
    # Keep one iOS graph for the existing installed Node wave if possible.
    companion = None
    if apple_targets.DESKTOP in roles and devices and (not chosen or len(devices) == 2):
        companion = devices[0]
    return roles, devices, chosen, companion


def pair_proof(companion, env):
    source = targets.identity(env)
    roles = ["native", companion]
    pr_mac.verify_files(OUT, None, roles, env, source["tree"])
    hashes = {role: digest(OUT / f"ci-native-evidence-{pr_mac.TARGETS[role]}.json") for role in roles}
    return hashlib.sha256(json.dumps(hashes, sort_keys=True).encode()).hexdigest()


def paired(companion, env):
    value = env.get("DESKTOP_PAIR")
    if not companion:
        check(not value, "Unselected desktop pair")
        return None
    if value == "single":
        return None
    check(value and env["MAC_EXECUTION"] in ("auto", "dual-sdk") and value == pair_proof(companion, env),
          "Wrong desktop pair receipt")
    return companion


def desktop(env):
    roles, _, _, companion = selection(env)
    check(apple_targets.DESKTOP in roles, "Unselected macOS SDK")
    check(env["MAC_EXECUTION"] in MODES, "Unknown hosted Mac execution policy")
    targets.identity(env)
    if companion and pair(["native", companion], env):
        proof = pair_proof(companion, env)
    else:
        supervise([[sdk_command("native", {})]], False)
        proof = "single"
    if companion:
        with open(env["GITHUB_OUTPUT"], "a") as output:
            print("pair=" + proof, file=output)


def prebuild(env):
    _, devices, chosen, companion = selection(env)
    check(chosen and devices == list(IOS), "Unselected early device")
    if not paired(companion, env):
        supervise([[sdk_command("device", {})]], False)


def diagnostic(role, env):
    _, devices, _, _ = selection(env)
    check(role in devices, "Unselected iOS diagnostic")
    targets.identity(env)
    if started(role).exists():
        print("Skipping diagnostic for an already started SDK", role, flush=True)
        return
    supervise([[sdk_command(role, {})]], False)


def pending(devices, chosen, early, built=None):
    prebuilt = bool(chosen) and set(devices) == set(IOS)
    check(early == ("success" if prebuilt else "skipped"), "Unexpected early device outcome")
    return [d for d in devices if d != built and (d != "device" or not prebuilt)]


def plan(env):
    _, devices, chosen, companion = selection(env)
    source = targets.identity(env)
    check(devices or chosen, "Empty Mac schedule")
    built = paired(companion, env)
    pending(devices, chosen, env["EARLY_DEVICE"], built)
    inputs = installed(env, source) if chosen else {}
    schedule = dict(source=source, devices=devices, suites=chosen, inputs=inputs)
    if built:
        schedule["paired"] = built
    return schedule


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
    cores, memory, pressure = resources()
    parallel, jobs, concurrency = budget(cores, memory, env["MAC_EXECUTION"])
    parallel = parallel and pressure == 1
    paths = suites(schedule["suites"])
    todo = pending(schedule["devices"], paths, env["EARLY_DEVICE"], schedule.get("paired"))
    overlap = bool(parallel and paths and todo)
    cap = {"AXIOM_PR_IOS_JOBS": str(jobs)} if overlap else {}
    ios = [sdk_command(name, cap) for name in todo]
    native = [tests("headless", paths, concurrency, schedule["source"])] if paths else []
    for role in ("headless", "browser"):
        for extension in (".tap", ".counts"):
            check(not (OUT / (role + extension)).exists(), "Stale Mac test output")
    try:
        ios_pair = pair(todo, env) if not native and todo == list(IOS) else {}
        if ios or native:
            seconds = ios_pair or supervise([ios, native], overlap)
        else:
            # Both SDKs were verified by the desktop step. Still produce
            # and re-read the schedule receipt, without starting an empty chain.
            check(schedule.get("paired") in schedule["devices"], "Empty Mac schedule")
            seconds = {}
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
        print("### Hosted Mac\n", file=output)
        if not ios_pair and seconds:
            details = ["Node + iOS" if overlap else "Serial"]
            if ios:
                details.append(f"iOS jobs {jobs if overlap else 6}")
            if native:
                details.append(f"Node concurrency {concurrency}")
            print(" · ".join(details), file=output)
        print("\nStep | Seconds\n---|---", file=output)
        for name in sorted(early):
            print(name, "|", "desktop pair" if schedule.get("paired") == name else "pre-Web step", file=output)
        for role, elapsed in seconds.items():
            print(role, "|", elapsed, file=output)


def reviewed_plan(identity, env):
    source = targets.identity(env)
    check(source == dict(run=str(identity["child"]), attempt=1, merge=identity["merge"], tree=identity["tree"])
          and identity["attempt"] == 1 and identity["parent"] != identity["child"],
          "Wrong reviewed consumer")
    chosen = mac_consumers.validate(identity["roles"], ["headless"])
    inputs = installed(env, source, producer=str(identity["parent"]))
    return dict(source=source, devices=[k for k,v in IOS.items() if v in identity["roles"]],
                suites=chosen, inputs=inputs, parent=identity["parent"])


def run_reviewed(identity, env):
    # Apple slices have already run in their own isolated homes. Never rebuild them here.
    from tools.ci import headless_native, test_mcp_sdk
    check(not REPORT.exists(), "Stale reviewed schedule")
    browser_in = OUT / "mcp-sdk/w5-browser-in.json"
    browser_out = OUT / "w5-browser-out.json"
    check(not browser_in.is_symlink() and browser_in.is_file()
          and 20 < browser_in.stat().st_size <= 8 * 1024 * 1024
          and re.fullmatch(r"[1-9][0-9]*:sha256:[a-f0-9]{64}:[a-f0-9]{64}", env.get("W5_BROWSER_IN", ""))
          and digest(browser_in) == env["W5_BROWSER_IN"].rsplit(":", 1)[1]
          and not browser_out.exists() and not browser_out.is_symlink(),
          "Missing or mismatched w5-browser capture")
    env["NATIVE_PROOF"] = headless_native.prepare(OUT, env)
    env["NATIVE_SEAL"] = seal(NATIVE)
    test_mcp_sdk.install_headless(ARCHIVE, producer=str(identity["parent"]))
    subprocess.run(["npm", "run", "build"], cwd="packages/axiom-mcp", check=True)
    schedule = reviewed_plan(identity, env)
    for role, paths in (("headless", suites(schedule["suites"])), ("browser", {BROWSER: 1})):
        check(paths and not any((OUT / (role + suffix)).exists() for suffix in (".tap", ".counts")),
              "Missing suites or stale result")
        entry = tests(role, paths, 1, schedule["source"])
        if role == "browser":
            entry = (entry[0], entry[1], dict(entry[2], AXIOM_W5_BROWSER_STAGE="native",
                                              AXIOM_W5_BROWSER_IN=str(browser_in.resolve()),
                                              AXIOM_W5_BROWSER_OUT=str(browser_out.resolve())))
        supervise([[entry]], False, reviewed_tests=True)
        counts(role, paths)
    check(not browser_out.is_symlink() and browser_out.is_file()
          and 20 < browser_out.stat().st_size <= 4 * 1024 * 1024,
          "Missing w5-browser native handoff")
    with REPORT.open("x") as output:
        json.dump(dict(plan=schedule, results=evidence(schedule)), output)


def verify_schedule(env):
    expected = (reviewed_plan(json.loads(env["BUNDLE_IDENTITY"]), env)
                if env.get("BUNDLE_IDENTITY") else plan(env))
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
    elif sys.argv[1:] == ["desktop"]:
        desktop(os.environ)
    elif sys.argv[1:] == ["prebuild"]:
        prebuild(os.environ)
    elif sys.argv[1] == "diagnostic" and len(sys.argv) == 3:
        diagnostic(sys.argv[2], os.environ)
    elif sys.argv[1] == "prepare" and len(sys.argv) == 5:
        prepare(sys.argv[3:], sys.argv[2])
    else:
        verify(sys.argv[1], os.environ)
