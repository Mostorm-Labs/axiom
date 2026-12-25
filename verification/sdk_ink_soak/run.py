#!/usr/bin/env python3
"""Run a timed ink probe against an interactive Windows desktop or a selected Android device."""

import argparse
from collections import Counter
import datetime as dt
import hashlib
import json
from pathlib import Path
import re
import secrets
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
PACKAGE = "dev.mostorm.axiom.inksoak"
PROFILES = {
    "mixed": "curve,circle,zigzag,short,style,switch,navigation,concurrent,history,lifecycle",
    "continuous": "continuous",
    "lifecycle": "lifecycle",
    "background": "plain,dots,grid",
}


def duration(text):
    match = re.fullmatch(r"(\d+)([smh])", text)
    if match:
        seconds = int(match[1]) * dict(s=1, m=60, h=3600)[match[2]]
        if 10 <= seconds <= 86400:
            return seconds
    raise argparse.ArgumentTypeError("Use 10s to 24h, e.g. 10m, 2h, 8h")


def verify_kit(root, platform):
    # The runner can also be used from source with explicit --apk or --exe.
    build = json.loads((root / "build-info.json").read_text(encoding="utf-8"))
    manifest = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
    if build["platform"] != platform or manifest["kind"] != "ink-soak-" + platform:
        raise RuntimeError("Wrong kit for the selected platform")
    required = ["android/AxiomInkSoak.apk"] if platform == "android" else [
        "windows/AxiomInkSoak.exe", "windows/axiom.dll", "windows/icudtl.dat"]
    for name in required:
        if hashlib.sha256((root / name).read_bytes()).hexdigest() != manifest["files"][name]:
            raise RuntimeError("Kit binary hash mismatch: " + name)
    return build


def execute(*args, timeout=15):
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
    if result.returncode:
        raise RuntimeError(result.stdout.decode(errors="replace")[-1200:])
    return result.stdout


def serial(adb, requested, port=None):
    prefix = [adb, "-P", str(port)] if port else [adb]
    devices = [row.split()[0] for row in execute(*prefix, "devices").decode().splitlines()
               if len(row.split()) >= 2 and row.split()[1] == "device"]
    if requested == "S65":
        devices = [s for s in devices if execute(*prefix, "-s", s, "shell", "getprop",
                   "ro.product.name").decode().strip().upper() == "S65"]
    elif requested:
        devices = [s for s in devices if s == requested]
    if len(devices) != 1:
        raise RuntimeError("Select exactly one online device with --device SERIAL or --device S65")
    return devices[0]


class Android:
    def __init__(self, args, run, output):
        self.args = args
        self.target = serial(args.adb, args.device, args.port)
        self.adb = [args.adb, *(["-P",str(args.port)] if args.port else []), "-s", self.target]
        self.run = run
        self.file = f"files/{run}.jsonl"
        self.offset = 0
        self.output = output

    def start(self):
        if self.args.apk:
            response = execute(*self.adb, "install", "-r", self.args.apk, timeout=120)
            if b"Success" not in response:
                raise RuntimeError(response.decode(errors="replace"))
        response = execute(*self.adb, "shell", "am", "start", "-W", "-n", PACKAGE + "/.SoakActivity",
                           "--es", "run", self.run, "--es", "phases", PROFILES[self.args.profile],
                           "--ei", "seconds", str(self.args.duration), "--ez", "s65",
                           "true" if self.args.expect == "s65" else "false", timeout=30)
        if b"Status: ok" not in response:
            raise RuntimeError(response.decode(errors="replace"))

    def read(self):
        # The probe flushes each JSON line to its own private file. No logcat clearing.
        data = execute(*self.adb, "exec-out", "run-as", PACKAGE, "tail", "-c",
                       "+" + str(self.offset + 1), self.file)
        if data.startswith(b"tail:") and not self.offset and b"No such file" in data:
            return b""
        if data and not data.startswith(b"{"):
            raise RuntimeError(data[:500].decode(errors="replace"))
        lines = data[:data.rfind(b"\n")+1]
        self.offset += len(lines)
        return lines

    def stop(self):
        execute(*self.adb, "shell", "am", "force-stop", PACKAGE)

    def check_exit(self):
        pass


class Windows:
    def __init__(self, args, run, output):
        self.args = args
        self.target = "Windows desktop"
        self.output = output
        self.file = output / "probe.jsonl"
        self.offset = 0

    def start(self):
        if sys.platform != "win32":
            raise RuntimeError("Run the Windows probe on the interactive Windows machine")
        with (self.output / "probe.log").open("wb") as log:
            self.process = subprocess.Popen([str(self.args.exe.resolve()), str(self.file),
                str(self.args.duration), PROFILES[self.args.profile], self.args.input],
                cwd=self.args.exe.resolve().parent, stdout=log, stderr=subprocess.STDOUT)

    def read(self):
        if self.file.exists():
            with self.file.open("rb") as log:
                log.seek(self.offset)
                data = log.read()
            lines = data[:data.rfind(b"\n")+1]
            self.offset += len(lines)
            if lines:
                return lines
        if self.process.poll() is not None:
            raise RuntimeError(f"Windows host exited before finish ({self.process.returncode}), see probe.log")
        return b""

    def check_exit(self):
        if self.process.wait(timeout=10) != 0:
            raise RuntimeError("Windows host failed at shutdown")

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait(timeout=10)


def collect(host, stream, seconds):
    start = last_progress = time.monotonic()
    last_print = -30000
    ops = strokes = 0
    events = Counter()
    while True:
        for raw in host.read().splitlines():
            stream.write(raw + b"\n")
            row = json.loads(raw)
            kind = row["kind"]
            events[kind] += 1
            if kind == "error":
                raise RuntimeError(row["message"])
            if kind == "finish":
                host.check_exit()
                return
            if kind == "op":
                last_progress = time.monotonic()
                ops += 1
                strokes += row["strokes"]
            if kind in ("start", "phase", "waiting", "recovery") or row["t"] - last_print >= 30000:
                print(f'{row["t"]/1000:.1f}s  {row["phase"]}  {ops} ops  {strokes} strokes  {events["lifecycle"]} lifecycle', flush=True)
                last_print = row["t"]
        now = time.monotonic()
        if now - last_progress > 35 or now - start > seconds + 60:
            raise TimeoutError("No completed operation for 35s or duration overrun")
        time.sleep(1)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--platform", choices=("windows", "android", "web", "ios"))
    p.add_argument("--matrix", type=Path, help="JSON array of named board targets")
    p.add_argument("--list-devices", action="store_true")
    p.add_argument("--adb-port", type=int, action="append", help="repeat for inventory")
    p.add_argument("--app", type=Path, help="signed iOS board probe")
    p.add_argument("--url", help="HTTPS RN Web Demo root")
    p.add_argument("--fixtures", type=Path, help="clipboard fixtures from the matching Web SDK")
    p.add_argument("--name",help="board target name, also used for a retry")
    p.add_argument("--objects", type=int, default=10000)
    p.add_argument("--layout", choices=["flat","grouped"],default="grouped")
    p.add_argument("--cache",choices=["default","low","medium","high","higher","extreme","maximum","ultra","unlimited"],default="default")
    p.add_argument("--duration", type=duration, default="10m")
    p.add_argument("--profile", choices=[*PROFILES,"board"], default="mixed")
    p.add_argument("--output", type=Path)
    p.add_argument("--min-cycles", type=int, default=0, help="minimum completed cycles per lifecycle action")
    p.add_argument("--device", help="ADB serial, S65, or named board probe device")
    p.add_argument("--adb", default="adb")
    p.add_argument("--expect", choices=("s65", "fallback"), default="s65")
    packaged = HERE / "android" / "AxiomInkSoak.apk"
    p.add_argument("--apk", type=Path, default=packaged if packaged.is_file() else None,
                   help="install the dedicated debug probe; optional if already installed")
    p.add_argument("--exe", type=Path, default=HERE / "windows" / "AxiomInkSoak.exe")
    p.add_argument("--input", choices=("pen", "touch", "both", "mouse"), default="both")
    args = p.parse_args(argv)
    if args.list_devices:
        from board_driver import inventory, running_ports
        inventory(args.adb,args.adb_port or running_ports())
        return 0
    if len(args.adb_port or [])>1:
        p.error("Use one --adb-port per target or use --matrix")
    args.port = args.adb_port[0] if args.adb_port else None
    if args.matrix or args.profile=="board":
        if not (HERE/"board_report.py").exists():
            p.error("Use the source runner for board scenarios. This kit only contains native ink probes.")
        from board_driver import matrix
        if not 100 <= args.objects <= 10000:
            p.error("--objects must be between 100 and 10000")
        if args.matrix:
            if args.platform:
                p.error("Use --matrix or --platform")
            devices=json.loads(args.matrix.read_text(encoding="utf-8"))
        else:
            if args.platform not in ("web","android","ios"):
                p.error("Board workloads require web, android or ios")
            device=dict(name=args.name or args.platform,platform=args.platform)
            if args.platform=="web":
                if not args.url or not args.fixtures:
                    p.error("Web requires --url and --fixtures")
                device.update(url=args.url,fixtures=args.fixtures)
            else:
                if not args.device:
                    p.error("Select an explicit --device")
                device.update(device=args.device,port=args.port or 5037,adb=args.adb,apk=args.apk,app=args.app)
            devices=[device]
        path=(args.output or Path("out/board-soak")/secrets.token_hex(8)).resolve()
        print("Evidence",path,flush=True)
        try:
            return matrix(devices,path,dict(seconds=args.duration,target=args.objects,layout=args.layout,cache=args.cache))
        except ValueError as error:
            p.error(str(error))
    if args.platform not in ("windows","android"):
        p.error("Choose --platform windows|android or --profile board")
    if args.input == "mouse" and (args.profile != "continuous" or args.platform != "windows"):
        p.error("Mouse input requires --platform windows --profile continuous")
    if args.profile == "background" and (args.platform != "windows" or args.duration < 30):
        p.error("Background comparison requires Windows and at least 30 seconds")
    if args.min_cycles and args.profile == "background":
        p.error("Background comparison does not run lifecycle cycles")
    if args.min_cycles < 0 or (args.min_cycles and args.profile == "continuous"):
        p.error("--min-cycles requires a non-negative count and a lifecycle scenario")
    if args.platform == "android" and not args.device:
        p.error("--device is required to prevent testing the wrong device")
    run = secrets.token_hex(8)
    stamp = dt.datetime.now(dt.timezone.utc)
    output = (args.output or Path("out/ink-soak") / (stamp.strftime("%Y%m%d-%H%M%S") + "-" + run)).resolve()
    output.mkdir(exist_ok=False, parents=True)
    print("Evidence", output, flush=True)
    info = {"run": run, "utc": stamp.isoformat(), "platform": args.platform, "seconds": args.duration,
            "profile": args.profile, "phases": PROFILES[args.profile].split(","),
            "mode": args.expect if args.platform == "android" else "windows",
            "minCycles": args.min_cycles, "input": args.input if args.platform == "windows" else "view"}
    failure = ""
    active = False
    try:
        if (HERE / "build-info.json").is_file():
            info["kit"] = verify_kit(HERE, args.platform)
        host = (Android if args.platform == "android" else Windows)(args, run, output)
        info["device"] = host.target
        artifact = args.apk if args.platform == "android" else args.exe
        if artifact:
            if "kit" in info:
                canonical = HERE / ("android/AxiomInkSoak.apk" if args.platform == "android"
                                    else "windows/AxiomInkSoak.exe")
                if not artifact.samefile(canonical):
                    raise RuntimeError("Use the source runner for a custom probe")
            info["probeSha256"] = hashlib.sha256(artifact.read_bytes()).hexdigest()
        (output / "run.json").write_text(json.dumps(info, indent=2), encoding="utf-8")
        with (output / "events.jsonl").open("xb", buffering=0) as stream:
            host.start()
            active = True
            collect(host, stream, args.duration)
            active = False
    except (Exception, KeyboardInterrupt) as error:
        failure = str(error) or type(error).__name__
        if active:
            try:
                host.stop()
            except Exception as stop_error:
                failure += f"; shutdown: {stop_error}"
    if failure:
        print(failure, file=sys.stderr)
        info["failure"] = failure
    (output / "run.json").write_text(json.dumps(info, indent=2), encoding="utf-8")
    from report import write_report
    result = write_report(output)
    for detail in result["failures"] + result["warnings"]:
        print(detail, file=sys.stderr)
    print(result["verdict"], info["mode"], output / "report.html")
    return int(result["verdict"] == "FAIL")


if __name__ == "__main__":
    sys.exit(main())
