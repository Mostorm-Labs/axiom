"""Device inventory and isolated RN/WASM workload; no public test hooks."""
from concurrent.futures import ThreadPoolExecutor
import datetime
import hashlib
import json
import os
import sys
from pathlib import Path
import plistlib
import re
import secrets
import subprocess
import tempfile
import time

HERE = Path(__file__).resolve().parent
PACKAGE = "dev.mostorm.axiom.boardsoak"


def command(args, timeout=20):
    p = subprocess.run(args, capture_output=True, timeout=timeout)
    if p.returncode:
        raise RuntimeError((p.stderr + p.stdout).decode(errors="replace")[-700:])
    return p.stdout


def adb_devices(adb, port):
    rows = command([adb, "-P", str(port), "devices", "-l"]).decode().splitlines()
    for line in rows:
        fields = line.split()
        if len(fields) >= 2 and fields[1] == "device":
            meta = dict(s.split(":", 1) for s in fields[2:] if ":" in s)
            yield dict(platform="android", port=port, device=fields[0], model=meta.get("model"),
                       product=meta.get("product"))


def running_ports():
    # Read existing local ADB listeners. Never probe devices or start servers on a port range.
    if sys.platform == "darwin":
        p = subprocess.run(["/usr/sbin/lsof","-nP","-iTCP","-sTCP:LISTEN","-a","-c","adb"],
                           capture_output=True,text=True,timeout=8)
        ports = {int(match[1]) for line in p.stdout.splitlines() if line.split()[:1]==["adb"]
                 and (match:=re.search(r"TCP (?:127\.0\.0\.1|\[::1\]):([0-9]+) ",line))}
        if ports:
            return sorted(ports)
    return [int(os.environ.get("ANDROID_ADB_SERVER_PORT","5037"))]


def inventory(adb, ports):
    for port in dict.fromkeys(ports):
        try:
            for row in adb_devices(adb, port):
                print(json.dumps(row, ensure_ascii=False))
        except (OSError, RuntimeError, subprocess.TimeoutExpired) as e:
            print(f"ADB {port} unavailable: {e}")
    if sys.platform == "darwin":
        rows = json.loads(command(["xcrun","xcdevice","list","--timeout","3"], 30))
        for row in rows:
            if not row.get("simulator") and "iphoneos" in row.get("platform",""):
                print(json.dumps(dict(platform="ios", device=row["name"], model=row["modelName"],
                                      interface=row.get("interface"), available=row["available"]),ensure_ascii=False))


class AndroidBoard:
    def __init__(self, cfg, output, run):
        self.cfg = cfg
        port = cfg.get("port", 5037)
        adb = cfg.get("adb", "adb")
        devices = list(adb_devices(adb, port))
        target = [d for d in devices if d["device"] == cfg["device"]]
        if not target:
            target = [d for d in devices if cfg["device"] in (d["model"], d["product"])]
        if not cfg["device"] or len(target)!=1:
            raise ValueError(f"Expected exactly one Android match on port {port}")
        self.adb = [adb, "-P", str(port), "-s", target[0]["device"]]
        self.file = f"files/{run}.jsonl"
        self.output = output
        self.reason = ""

    def launch(self, spec):
        apk = self.cfg.get("apk")
        if apk:
            # Refuse accidental replacement of an ordinary Demo or product.
            tools = Path(os.environ.get("ANDROID_HOME","")) / "build-tools"
            aapt = next(reversed(sorted(tools.glob("*/aapt"))), "aapt")
            badging = command([aapt, "dump", "badging", apk])
            if not badging.startswith(f"package: name='{PACKAGE}' ".encode()):
                raise ValueError("Expected dedicated soak APK")
            # Skip unnecessary OTA transfers and package-replacement restarts.
            current = subprocess.run([*self.adb,"shell","pm","path",PACKAGE],capture_output=True,timeout=12)
            installed = False
            match = re.fullmatch(rb"package:(/data/app/[a-zA-Z0-9.=_~/+-]+/base\.apk)",current.stdout.strip())
            if match:
                result = subprocess.run([*self.adb,"shell","sha256sum",match[1].decode()],
                                        capture_output=True,timeout=25)
                installed = result.returncode==0 and result.stdout.startswith(
                    hashlib.sha256(Path(apk).read_bytes()).hexdigest().encode()+b" ")
            if not installed and b"Success" not in command([*self.adb, "install","-r",apk],180):
                raise RuntimeError("APK installation failed")
        result = command([*self.adb, "shell","am","start","-S","-W","-n",
                          PACKAGE+"/com.axiomsdkconsumer.MainActivity","--es","soak",spec],45)
        if b"Status: ok" not in result:
            raise RuntimeError(result.decode(errors="replace")[-600:])

    def read(self, offset):
        data = command([*self.adb,"exec-out","run-as",PACKAGE,"tail","-c",f"+{offset+1}",self.file])
        if b"No such file" in data and not offset:
            self.reason = "the test Activity did not create its run log; check foreground and unlock, then retry without --apk"
            return b""
        self.reason = ""
        if data and not data.startswith(b"{"):
            raise RuntimeError(data[:300].decode(errors="replace"))
        return data

    def stop(self):
        command([*self.adb,"shell","am","force-stop",PACKAGE])


class AppleBoard:
    def __init__(self, cfg, output, run):
        self.cfg = cfg
        self.device = cfg["device"]
        self.run = run
        self.file = f"Documents/{run}.jsonl"
        self.output = output
        # ios-deploy takes a hardware UDID, not a display name or CoreDevice UUID.
        self.usb = os.environ.get("AXIOM_IOS_DEPLOY") if re.fullmatch(
            r"(?:[0-9a-fA-F]{8}-[0-9a-fA-F]{16}|[0-9a-fA-F]{40})", self.device) else None

    def invoke(self, operation, *params, timeout=25, budget=float("inf")):
        return command(["xcrun","devicectl","device",*operation.split(),"--device",self.device,
                        "--timeout",str(timeout),*params],min(timeout+10, budget))

    def launch(self, spec):
        app = self.cfg.get("app")
        if app:
            with (Path(app)/"Info.plist").open("rb") as f:
                if plistlib.load(f)["CFBundleIdentifier"] != PACKAGE:
                    raise ValueError("Expected dedicated iOS soak application")
            self.invoke("install app", app, timeout=180)
        self.invoke("process launch","--terminate-existing","--environment-variables",
                    json.dumps({"AXIOM_SOAK":spec}), PACKAGE)

    def copy_log(self, dest, usb, budget):
        if usb:
            command([self.usb, "--id", self.device, "--no-wifi", "--timeout", "12",
                     "--bundle_id", PACKAGE, "--download=/"+self.file, "--to", dest], min(22, budget))
            return (dest/self.file).read_bytes()
        path = dest/"progress.jsonl"
        self.invoke("copy from","--domain-type","appDataContainer","--domain-identifier",PACKAGE,
                    "--source",self.file,"--destination",path, timeout=12, budget=budget)
        return path.read_bytes()

    def read(self, offset, deadline):
        for usb in (False, True):
            started = time.monotonic()
            if started >= deadline:
                raise TimeoutError("iOS evidence collection deadline exceeded")
            attempt = dict(utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                           transport="ios-deploy" if usb else "devicectl", offset=offset)
            try:
                with tempfile.TemporaryDirectory(dir=self.output) as tmp:
                    data = self.copy_log(Path(tmp), usb, deadline-started)
                attempt["bytes"] = len(data)
                break
            except (RuntimeError, subprocess.TimeoutExpired, FileNotFoundError) as exc:
                attempt["error"] = str(exc)
                if usb or not self.usb or time.monotonic() >= deadline:
                    raise RuntimeError(str(exc)) from exc
            finally:
                attempt["elapsedMs"] = round(1000*(time.monotonic()-started))
                with (self.output/"collection.jsonl").open("a", encoding="utf-8") as log:
                    print(json.dumps(attempt), file=log)
        # Every transfer is a full snapshot. Only newline-terminated records
        # were accepted before this read, so a partial last line is re-read.
        if offset and (len(data) < offset or data[:offset] != (self.output/"events.jsonl").read_bytes()):
            raise ValueError("iOS log truncated or previously accepted prefix changed")
        return data[offset:]

    def stop(self):
        # No PID search / mass termination. The finite job remains in its own sandbox
        # when the connection disappears. A later start replaces only the same probe.
        pass


def collect_device(host, spec, seconds, file, stop):
    host.launch(spec)
    deadline = time.monotonic()+seconds+150
    last = time.monotonic()
    error = ""
    apple = isinstance(host, AppleBoard)
    try:
        with file.open("xb", buffering=0) as stream:
            while not stop.is_set():
                cutoff = min(deadline, last+70)
                if time.monotonic() >= cutoff:
                    break
                try:
                    data = host.read(stream.tell(), cutoff) if apple else host.read(stream.tell())
                    error = ""
                except (RuntimeError,subprocess.TimeoutExpired) as e:
                    error = str(e)
                    time.sleep(max(0, min(3, cutoff-time.monotonic())))
                    continue
                if time.monotonic() >= cutoff:
                    break
                complete = data[:data.rfind(b"\n")+1]
                if complete:
                    rows = [json.loads(raw) for raw in complete.splitlines()]
                    if apple:
                        for i, row in enumerate(rows):
                            first = not stream.tell() and i == 0
                            if row["kind"] == "start":
                                if not first or row.get("run") != host.run:
                                    raise ValueError("Unexpected iOS run ID or repeated start")
                            elif first and row["kind"] != "error":
                                raise ValueError("Missing iOS start record")
                    stream.write(complete)
                    for row in rows:
                        if row["kind"] in ("error","finish"):
                            return
                        if row["kind"] in ("op","navigation","phase"):
                            last = time.monotonic()
                time.sleep(max(0, min(6 if apple else 1.5, last+70-time.monotonic())))
        if error:
            raise TimeoutError("Evidence collection failed before progress deadline: "+error)
        reason = getattr(host,"reason","") or "probe stopped responding"
        raise TimeoutError("Stopped or no progress for 70s: "+reason)
    except BaseException:
        host.stop()
        raise


def collect_web(cfg, spec, seconds, output, stop):
    from urllib.parse import urlparse
    if urlparse(cfg["url"]).scheme != "https":
        raise ValueError("Use HTTPS for the installed SDK Demo")
    with (output/"browser.log").open("wb") as log:
        process = subprocess.Popen(["node",HERE/"board/web.mjs",cfg["url"],cfg["fixtures"],
            spec,output/"events.jsonl"],stdout=log,stderr=subprocess.STDOUT)
        deadline=time.monotonic()+seconds+150
        try:
            while process.poll() is None and time.monotonic()<deadline and not stop.is_set():
                time.sleep(1)
            if process.poll()!=0:
                raise RuntimeError("Chrome test failed or timed out; see browser.log")
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=15)


def run_one(cfg, root, options, stop):
    name = cfg["name"]
    platform = cfg["platform"]
    out = root/name
    out.mkdir()
    run = secrets.token_hex(8)
    info = dict(run=run, platform=platform, name=name, **options,
                utc=datetime.datetime.now(datetime.timezone.utc).isoformat())
    if platform=="android":
        info["port"] = cfg.get("port", 5037)
    path = out/"run.json"
    def save():
        path.write_text(json.dumps(info, indent=2),encoding="utf-8")
    save()
    print(f"{name} starting {out}", flush=True)
    try:
        seconds = options["seconds"]
        spec = f'{run}:{seconds}:{options["target"]}:{options["cache"]}:{options["layout"]}'
        artifact = cfg.get({"android":"apk","ios":"app","web":"fixtures"}[platform])
        if artifact:
            path_to_hash=Path(artifact)
            if platform=="ios":
                path_to_hash=path_to_hash/"main.jsbundle"
            info["artifactSha256"]=hashlib.sha256(path_to_hash.read_bytes()).hexdigest()
            save()
        if platform=="web":
            collect_web(cfg,spec,seconds,out,stop)
        else:
            host = (AndroidBoard if platform=="android" else AppleBoard)(cfg,out,run)
            collect_device(host,spec,seconds,out/"events.jsonl",stop)
    except Exception as e:
        info["failure"] = str(e) or type(e).__name__
        save()
    from board_report import evaluate
    summary = evaluate(out)
    print(f'{name} {summary["verdict"]} {summary["failures"]}', flush=True)
    return summary


def validate(devices):
    names, endpoints = set(),set()
    for cfg in devices:
        name=cfg["name"]
        if not re.fullmatch(r"[A-Za-z0-9_-]{1,60}",name) or name.lower() in names:
            raise ValueError("Names must be unique short identifiers")
        names.add(name.lower())
        if cfg["platform"] not in ("android","ios","web"):
            raise ValueError("Expected android, ios or web")
        if cfg["platform"]=="web" and (not cfg.get("fixtures") or not cfg.get("url")):
            raise ValueError("Web requires url and fixtures")
        if cfg["platform"]!="web" and not cfg.get("device"):
            raise ValueError("Select a device explicitly")
        endpoint=(cfg["platform"],cfg.get("device",cfg.get("url")))
        if not endpoint[1] or endpoint in endpoints:
            raise ValueError("Each device must be selected once")
        endpoints.add(endpoint)
    if not devices or len(devices)>12:
        raise ValueError("Select between 1 and 12 targets")


def matrix(devices, root, options):
    import threading
    validate(devices)
    stop = threading.Event()
    root.mkdir(exist_ok=False,parents=True)
    with ThreadPoolExecutor(max_workers=len(devices)) as pool:
        futures = [pool.submit(run_one,d,root,options,stop) for d in devices]
        try:
            results=[task.result() for task in futures]
        except KeyboardInterrupt:
            stop.set()
            raise
    from board_report import compare
    return compare(root,results)
