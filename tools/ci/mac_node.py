"""CI-03 Node setup. Run the controller's code in the admitted product checkout."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tarfile
import tempfile


def mac_node_seed(lock: dict, cache: Path, *, offline: bool = False) -> bytes:
    """Return exactly the bytes verified against the reviewed Mac ARM64 pin."""
    node = lock["dependencies"]["node"]
    version = node["version"]
    info = node["archives"]["darwin-arm64"]
    if version != "24.18.0" or info["extension"] != "tar.gz":
        raise ValueError("Unexpected CI-03 Node archive")
    filename = f"node-v{version}-darwin-arm64.tar.gz"
    seed = cache / filename
    if not offline:
        cache.mkdir(mode=0o700, parents=True, exist_ok=True)
    directory = cache.lstat()
    if not stat.S_ISDIR(directory.st_mode) or directory.st_uid != os.getuid() or directory.st_mode & 0o022:
        raise ValueError("Unsafe Node cache")
    try:
        entry = seed.lstat()
        if stat.S_ISREG(entry.st_mode) and entry.st_size <= 64 * 1024 * 1024:
            data = seed.read_bytes()
            if hashlib.sha256(data).hexdigest() == info["sha256"]:
                print(f"Verified cached {filename}", flush=True)
                return data
    except FileNotFoundError:
        pass
    if offline:
        raise ValueError(f"Missing or corrupt Node seed: {seed}")
    with tempfile.TemporaryDirectory(dir=cache) as temporary:
        candidate = Path(temporary) / filename
        # curl's max-time resets per attempt and retry-max-time can be
        # exceeded by the last transfer. Bound the whole process including sleeps.
        subprocess.run([
            "/usr/bin/curl", "-q", "--fail", "--silent", "--show-error", "--proto", "=https",
            "--connect-timeout", "10", "--speed-limit", "65536", "--speed-time", "20",
            "--max-time", "100", "--retry", "2", "--retry-all-errors", "--retry-delay", "2",
            "--retry-max-time", "180", "--max-filesize", str(64 * 1024 * 1024),
            "--output", str(candidate), f"https://nodejs.org/dist/v{version}/{filename}",
        ], check=True, timeout=180)
        data = candidate.read_bytes()
        if hashlib.sha256(data).hexdigest() != info["sha256"]:
            raise ValueError(f"Unexpected Node SHA-256 for {filename}")
        candidate.chmod(0o600)
        candidate.replace(seed)
        print(f"Verified and cached {filename}", flush=True)
        return data


def install(lock: dict, cache: Path, deps: Path) -> None:
    # mac-identity.sh already authenticated the assignment and both trees.
    if (os.environ.get("RUNNER_OS"), os.environ.get("RUNNER_ARCH")) != ("macOS", "ARM64"):
        raise ValueError("Mac Node seed requires Darwin ARM64")
    data = mac_node_seed(lock, cache)
    version = lock["dependencies"]["node"]["version"]
    deps.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=deps) as tmp:
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as package:
            package.extractall(tmp, filter="data")
        staged = Path(tmp) / f"node-v{version}-darwin-arm64"
        binary = staged / "bin/node"
        if subprocess.check_output([binary, "--version"], text=True, timeout=10).strip() != "v" + version:
            raise ValueError("Installed Node version does not match product lock")
        (staged / ".canvas-poc-version").write_text(version + "\n", encoding="utf-8")
        destination = deps / "node"
        if destination.exists():
            shutil.rmtree(destination)
        staged.replace(destination)


def main() -> None:
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--mac-node-seed", type=Path, help="Populate the public cache")
    mode.add_argument("--check-mac-node-seed", type=Path, help="Verify the public cache offline")
    mode.add_argument("--install", type=Path, help="Install from the verified cache into the product tree")
    args = parser.parse_args()
    # The controller may be newer than the tagged product. Never select its
    # lock or run the product bootstrap's (possibly unbounded) downloader.
    revision = os.environ["GITHUB_SHA"] if args.install else "HEAD"
    pinned = subprocess.check_output(["git", "--no-replace-objects", "show", revision + ":deps.lock.json"])
    if Path("deps.lock.json").read_bytes() != pinned:
        raise ValueError("Product lock differs from the checked-out commit")
    lock = json.loads(pinned)
    if args.install:
        install(lock, args.install, Path.cwd() / ".deps")
    else:
        mac_node_seed(lock, args.check_mac_node_seed or args.mac_node_seed, offline=bool(args.check_mac_node_seed))


if __name__ == "__main__":
    main()
