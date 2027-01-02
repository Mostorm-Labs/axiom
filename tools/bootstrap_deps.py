#!/usr/bin/env python3
"""Materialize locked Canvas POC dependencies into the ignored .deps directory.

The lock file is the source of truth. This script deliberately refuses to use a
moving branch after checkout and verifies every resulting Git revision. Skia's
own sync-deps/GN steps stay explicit because they are expensive and platform
specific.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile


ROOT = Path(__file__).resolve().parents[1]
LOCK_PATH = ROOT / "deps.lock.json"
DEPS = ROOT / ".deps"


def run(*args: str, cwd: Path | None = None) -> None:
    print("+", " ".join(args), flush=True)
    subprocess.run(args, cwd=cwd, check=True)


def output(*args: str, cwd: Path | None = None) -> str:
    return subprocess.check_output(args, cwd=cwd, text=True).strip()


def clone_pinned(name: str, url: str, revision: str) -> Path:
    destination = DEPS / name
    marker = destination / ".canvas-poc-revision"
    if marker.exists():
        actual = marker.read_text(encoding="utf-8").strip()
        if actual != revision:
            raise RuntimeError(f"{name}: expected {revision}, got archive {actual}")
        return destination
    if not destination.exists():
        run("git", "clone", "--filter=blob:none", "--no-checkout", url, str(destination))
    run("git", "fetch", "--depth=1", "origin", revision, cwd=destination)
    run("git", "checkout", "--detach", "FETCH_HEAD", cwd=destination)
    actual = output("git", "rev-parse", "HEAD", cwd=destination)
    if actual != revision:
        raise RuntimeError(f"{name}: expected {revision}, got {actual}")
    return destination


def github_archive(name: str, url: str, revision: str) -> Path:
    """Fetch via authenticated GitHub API when local HTTPS Git is unavailable."""
    destination = DEPS / name
    marker = destination / ".canvas-poc-revision"
    if marker.exists() and marker.read_text(encoding="utf-8").strip() == revision:
        return destination
    parts = url.removesuffix(".git").split("github.com/", 1)
    if len(parts) != 2:
        raise RuntimeError(f"archive fallback only supports GitHub URLs: {url}")
    repository = parts[1]
    with tempfile.TemporaryDirectory(prefix="canvas-poc01-") as temporary:
        archive = Path(temporary) / "source.tar.gz"
        with archive.open("wb") as output_file:
            print(f"+ gh api repos/{repository}/tarball/{revision}", flush=True)
            subprocess.run(
                ["gh", "api", f"repos/{repository}/tarball/{revision}"],
                stdout=output_file,
                check=True,
            )
        extract_root = Path(temporary) / "extract"
        extract_root.mkdir()
        with tarfile.open(archive, "r:gz") as source:
            source.extractall(extract_root)
        children = list(extract_root.iterdir())
        if len(children) != 1 or not children[0].is_dir():
            raise RuntimeError(f"unexpected GitHub archive layout for {repository}")
        if destination.exists():
            shutil.rmtree(destination)
        shutil.move(str(children[0]), destination)
    marker.write_text(revision + "\n", encoding="utf-8")
    return destination


def github_codeload_archive(name: str, url: str, revision: str) -> Path:
    parts = url.removesuffix(".git").split("github.com/", 1)
    if len(parts) != 2:
        raise RuntimeError(f"codeload fallback only supports GitHub URLs: {url}")
    repository = parts[1]
    destination = DEPS / name
    marker = destination / ".canvas-poc-revision"
    if marker.exists() and marker.read_text(encoding="utf-8").strip() == revision:
        return destination
    archive = DEPS / "downloads" / f"{name}-{revision}.tar.gz"
    archive.parent.mkdir(parents=True, exist_ok=True)
    print(f"+ resumable codeload {repository}@{revision}", flush=True)
    subprocess.run(
        [
            "curl", "-L", "--fail", "--retry", "10", "--retry-all-errors",
            "--continue-at", "-", "--output", str(archive),
            f"https://codeload.github.com/{repository}/tar.gz/{revision}",
        ],
        check=True,
    )
    with tempfile.TemporaryDirectory(prefix="canvas-poc01-") as temporary:
        extract_root = Path(temporary) / "extract"
        extract_root.mkdir()
        with tarfile.open(archive, "r:gz") as source:
            source.extractall(extract_root)
        children = list(extract_root.iterdir())
        if len(children) != 1 or not children[0].is_dir():
            raise RuntimeError(f"unexpected codeload layout for {repository}")
        if destination.exists():
            shutil.rmtree(destination)
        shutil.move(str(children[0]), destination)
    marker.write_text(revision + "\n", encoding="utf-8")
    return destination


def raw_core_sources(name: str, url: str, revision: str) -> Path:
    parts = url.removesuffix(".git").split("github.com/", 1)
    if len(parts) != 2:
        raise RuntimeError(f"raw fallback only supports GitHub URLs: {url}")
    repository = parts[1]
    destination = DEPS / name
    marker = destination / ".canvas-poc-revision"
    if marker.exists() and marker.read_text(encoding="utf-8").strip() == revision:
        return destination
    if destination.exists():
        shutil.rmtree(destination)
    destination.mkdir(parents=True, exist_ok=True)
    if name == "nlohmann-json":
        files = ["single_include/nlohmann/json.hpp"]
    elif name == "xxhash":
        files = ["xxhash.c", "xxhash.h"]
    else:
        return github_archive(name, url, revision)
    for relative in files:
        download(
            f"https://raw.githubusercontent.com/{repository}/{revision}/{relative}",
            destination / relative,
        )
    marker.write_text(revision + "\n", encoding="utf-8")
    return destination


def verify_sha256(path: Path, expected: str) -> None:
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != expected:
        raise RuntimeError(f"{path}: expected SHA-256 {expected}, got {digest}")


def semantic_platform_asset_key(system: str | None = None, machine: str | None = None) -> str:
    """Return the explicitly supported protoc asset key for semantic-codec builds.

    Windows is intentionally not handled here: the hosted semantic-codec job is
    Linux-based and the Windows toolchain is owned by its separate CI contract.
    Keeping this mapping explicit prevents silently selecting an ABI-incompatible
    binary on a developer machine.
    """
    system = system or platform.system()
    machine = machine or platform.machine()
    normalized_system = system.lower()
    normalized_machine = machine.lower()
    if normalized_system == "linux" and normalized_machine in {"x86_64", "amd64"}:
        return "linux-x86_64"
    if normalized_system == "darwin" and normalized_machine in {"arm64", "aarch64", "x86_64", "amd64"}:
        return "darwin-universal"
    raise RuntimeError(f"semantic-codec protoc asset is unsupported on {system}/{machine}")


def semantic_dependency_plan(lock: dict, system: str | None = None, machine: str | None = None) -> dict:
    protobuf = lock["dependencies"]["protobuf"]
    abseil = lock["dependencies"]["abseil"]
    asset_key = semantic_platform_asset_key(system, machine)
    asset = protobuf["protoc_assets"][asset_key]
    return {
        "protobuf_version": protobuf["version"],
        "protobuf_edition": protobuf["edition"],
        "protobuf_source_url": protobuf["source_url"],
        "protobuf_source_sha256": protobuf["source_sha256"],
        "protobuf_asset_key": asset_key,
        "protobuf_asset_url": asset["url"],
        "protobuf_asset_sha256": asset["sha256"],
        "abseil_version": abseil["version"],
        "abseil_source_url": abseil["source_url"],
        "abseil_source_sha256": abseil["source_sha256"],
    }


def _safe_member_path(destination: Path, name: str) -> Path:
    if not name or Path(name).is_absolute():
        raise RuntimeError(f"archive contains an unsafe absolute path: {name!r}")
    target = (destination / Path(name)).resolve()
    root = destination.resolve()
    if target != root and root not in target.parents:
        raise RuntimeError(f"archive contains a path traversal entry: {name!r}")
    return target


def safe_extract_zip(archive: Path, destination: Path) -> None:
    destination.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archive) as source:
        for info in source.infolist():
            target = _safe_member_path(destination, info.filename)
            if info.is_dir():
                target.mkdir(parents=True, exist_ok=True)
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            with source.open(info) as input_file, target.open("wb") as output_file:
                shutil.copyfileobj(input_file, output_file)


def safe_extract_tar(archive: Path, destination: Path) -> None:
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive, "r:gz") as source:
        for member in source.getmembers():
            target = _safe_member_path(destination, member.name)
            if member.isdir():
                target.mkdir(parents=True, exist_ok=True)
                continue
            if not member.isfile():
                raise RuntimeError(f"archive contains unsupported entry: {member.name!r}")
            target.parent.mkdir(parents=True, exist_ok=True)
            extracted = source.extractfile(member)
            if extracted is None:
                raise RuntimeError(f"archive member cannot be read: {member.name!r}")
            with extracted, target.open("wb") as output_file:
                shutil.copyfileobj(extracted, output_file)


def _single_directory(root: Path, label: str) -> Path:
    children = [child for child in root.iterdir() if child.is_dir()]
    if len(children) != 1:
        raise RuntimeError(f"unexpected {label} archive layout")
    return children[0]


def _replace_directory(source: Path, destination: Path) -> None:
    temporary = destination.with_name(destination.name + ".staging")
    if temporary.exists():
        shutil.rmtree(temporary)
    shutil.move(str(source), temporary)
    backup = destination.with_name(destination.name + ".previous")
    if backup.exists():
        shutil.rmtree(backup)
    if destination.exists():
        destination.rename(backup)
    temporary.rename(destination)
    if backup.exists():
        shutil.rmtree(backup)


def bootstrap_semantic(lock: dict) -> Path:
    """Build and atomically install the pinned semantic protobuf toolchain."""
    plan = semantic_dependency_plan(lock)
    downloads = DEPS / "downloads"
    downloads.mkdir(parents=True, exist_ok=True)
    protobuf_archive = downloads / f"protobuf-{plan['protobuf_version']}.tar.gz"
    abseil_archive = downloads / f"abseil-{plan['abseil_version']}.tar.gz"
    protoc_archive = downloads / f"protoc-{plan['protobuf_version']}-{plan['protobuf_asset_key']}.zip"
    download(plan["protobuf_source_url"], protobuf_archive, plan["protobuf_source_sha256"])
    download(plan["abseil_source_url"], abseil_archive, plan["abseil_source_sha256"])
    download(plan["protobuf_asset_url"], protoc_archive, plan["protobuf_asset_sha256"])

    staging_root = Path(tempfile.mkdtemp(prefix="canvas-semantic-", dir=DEPS))
    try:
        source_root = staging_root / "sources"
        source_root.mkdir()
        safe_extract_tar(protobuf_archive, source_root / "protobuf")
        safe_extract_tar(abseil_archive, source_root / "abseil")
        protobuf_source = _single_directory(source_root / "protobuf", "protobuf source")
        abseil_source = _single_directory(source_root / "abseil", "abseil source")
        build_root = staging_root / "build"
        install_root = staging_root / "install"
        abseil_build = build_root / "abseil"
        run(
            "cmake", "-S", str(abseil_source), "-B", str(abseil_build), "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_STANDARD=20",
            f"-DCMAKE_INSTALL_PREFIX={install_root}",
            "-DABSL_BUILD_TESTING=OFF", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
        )
        run("cmake", "--build", str(abseil_build), "--target", "install")

        protobuf_build = build_root / "protobuf"
        absl_config = install_root / "lib" / "cmake" / "absl"
        run(
            "cmake", "-S", str(protobuf_source), "-B", str(protobuf_build), "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_STANDARD=20",
            f"-DCMAKE_INSTALL_PREFIX={install_root}",
            "-Dprotobuf_BUILD_TESTS=OFF", "-Dprotobuf_BUILD_CONFORMANCE=OFF",
            "-Dprotobuf_BUILD_EXAMPLES=OFF", "-Dprotobuf_BUILD_LIBPROTOC=ON",
            "-Dprotobuf_BUILD_PROTOC_BINARIES=ON", "-Dprotobuf_ABSL_PROVIDER=package",
            f"-DCMAKE_PREFIX_PATH={install_root}", f"-Dabsl_DIR={absl_config}",
            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON", "-Dprotobuf_BUILD_SHARED_LIBS=OFF",
        )
        run("cmake", "--build", str(protobuf_build), "--target", "install")

        # The release binary is still checked and retained as a reproducible
        # generator fixture. The installed source build is the runtime used by
        # CMake consumers, so generator and runtime come from one lock.
        protoc_staging = staging_root / "protoc"
        safe_extract_zip(protoc_archive, protoc_staging)
        packaged_protoc = protoc_staging / "bin" / ("protoc.exe" if os.name == "nt" else "protoc")
        if not packaged_protoc.exists():
            raise RuntimeError(f"protoc archive did not contain {packaged_protoc}")
        installed_protoc = install_root / "bin" / ("protoc.exe" if os.name == "nt" else "protoc")
        if not installed_protoc.exists():
            raise RuntimeError(f"protobuf install did not produce {installed_protoc}")
        marker = install_root / ".canvas-semantic-toolchain.json"
        marker.write_text(json.dumps({"format": "canvas-semantic-toolchain-v1", **plan}, indent=2) + "\n", encoding="utf-8")
        destination = DEPS / "protobuf"
        _replace_directory(install_root, destination)
        return destination
    except Exception:
        shutil.rmtree(staging_root, ignore_errors=True)
        raise
    finally:
        if staging_root.exists():
            shutil.rmtree(staging_root, ignore_errors=True)


def bootstrap_homebrew_protoc(lock: dict) -> None:
    """Copy the locked-version Homebrew protoc into the shared cache.

    The semantic runtime remains the lock-built static toolchain. Homebrew is
    used only for the protoc executable when explicitly requested, and the
    wrapper supplies Homebrew's dynamic library search paths when CMake invokes
    it through ``.deps/protobuf/bin/protoc``.
    """
    if platform.system() != "Darwin":
        raise RuntimeError("--homebrew-protoc is supported only on macOS")
    protobuf = lock["dependencies"]["protobuf"]
    expected_version = protobuf["version"]
    brew_prefix = Path(output("brew", "--prefix", "protobuf"))
    brew_abseil_prefix = Path(output("brew", "--prefix", "abseil"))
    brew_protoc = brew_prefix / "bin" / "protoc"
    if not brew_protoc.exists():
        raise RuntimeError(f"Homebrew protoc was not found: {brew_protoc}")
    actual_version = output(str(brew_protoc), "--version")
    if actual_version != f"libprotoc {expected_version}":
        raise RuntimeError(
            f"Homebrew protoc version mismatch: expected {expected_version}, got {actual_version}"
        )
    destination_bin = DEPS / "protobuf" / "bin"
    if not destination_bin.is_dir():
        raise RuntimeError("--homebrew-protoc requires an existing .deps/protobuf toolchain")

    versioned_name = f"protoc-{expected_version}.0"
    brew_copy_name = f"protoc-brew-{expected_version}.0"
    brew_copy = destination_bin / brew_copy_name
    temporary_copy = destination_bin / f".{brew_copy_name}.partial"
    if temporary_copy.exists():
        temporary_copy.unlink()
    shutil.copy2(brew_protoc.resolve(), temporary_copy)
    temporary_copy.replace(brew_copy)
    wrapper = destination_bin / versioned_name
    wrapper.write_text(
        "#!/bin/sh\n"
        "set -eu\n"
        f"export DYLD_LIBRARY_PATH=\"{brew_prefix / 'lib'}:{brew_abseil_prefix / 'lib'}${{DYLD_LIBRARY_PATH:+:${{DYLD_LIBRARY_PATH}}}}\"\n"
        f"exec \"$(dirname \"$0\")/{brew_copy_name}\" \"$@\"\n",
        encoding="utf-8",
    )
    wrapper.chmod(0o755)


def download(url: str, path: Path, sha256: str | None = None) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists() and sha256:
        try:
            verify_sha256(path, sha256)
            return
        except RuntimeError:
            path.unlink()
    if not path.exists():
        print(f"+ download {url} -> {path}", flush=True)
        partial = path.with_suffix(path.suffix + ".partial")
        if shutil.which("curl"):
            subprocess.run(
                [
                    "curl", "-L", "--fail", "--retry", "10",
                    "--retry-all-errors", "--continue-at", "-", "--output",
                    str(partial), url,
                ],
                check=True,
            )
        else:
            with urllib.request.urlopen(url) as response, partial.open("wb") as target:
                shutil.copyfileobj(response, target)
        partial.replace(path)
    if sha256:
        verify_sha256(path, sha256)


def bootstrap_core(lock: dict, use_archives: bool, use_raw: bool) -> None:
    for key, directory in (
        ("googletest", "googletest"),
        ("nlohmann_json", "nlohmann-json"),
        ("xxhash", "xxhash"),
    ):
        dependency = lock["dependencies"][key]
        if use_raw:
            raw_core_sources(directory, dependency["url"], dependency["commit"])
        elif use_archives:
            github_archive(directory, dependency["url"], dependency["commit"])
        else:
            clone_pinned(directory, dependency["url"], dependency["commit"])


def bootstrap_skia(lock: dict, sync: bool) -> None:
    dependency = lock["dependencies"]["skia"]
    skia = clone_pinned("skia", dependency["url"], dependency["commit"])
    font = skia / lock["dependencies"]["roboto_regular"]["source"].split("skia/", 1)[1]
    if not font.exists():
        raise RuntimeError(f"Skia checkout did not contain {font}")
    verify_sha256(font, lock["dependencies"]["roboto_regular"]["sha256"])
    if sync:
        run(sys.executable, "tools/git-sync-deps", cwd=skia)
        # Skia's dependency sync checks out GN sources but does not materialize
        # the host executable expected by the documented GN/Ninja workflow.
        # fetch-gn pins its CIPD revision in the selected Skia commit.
        run(sys.executable, "bin/fetch-gn", cwd=skia)


def bootstrap_skia_archive(lock: dict, sync: bool) -> None:
    dependency = lock["dependencies"]["skia"]
    revision = dependency["commit"]
    skia = github_codeload_archive("skia", dependency["url"], revision)
    font = skia / lock["dependencies"]["roboto_regular"]["source"].split("skia/", 1)[1]
    verify_sha256(font, lock["dependencies"]["roboto_regular"]["sha256"])
    if sync:
        run(sys.executable, "tools/git-sync-deps", cwd=skia)
        run(sys.executable, "bin/fetch-gn", cwd=skia)


def bootstrap_font(lock: dict) -> None:
    skia = lock["dependencies"]["skia"]
    for dependency, filename in (
        ("roboto_regular", "Roboto-Regular.ttf"),
        ("noto_sans_cjk_subset", "NotoSansCJK-VF-subset.otf.ttc"),
    ):
        font = lock["dependencies"][dependency]
        relative = font["source"].split("skia/", 1)[1]
        download(
            f"https://raw.githubusercontent.com/google/skia/{skia['commit']}/{relative}",
            DEPS / "assets" / filename,
            font["sha256"],
        )


def bootstrap_web(lock: dict) -> None:
    dependency = lock["dependencies"]["emscripten"]
    emsdk = DEPS / "emsdk"
    tag = dependency["version"]
    if not emsdk.exists():
        run("git", "clone", "--depth=1", "--branch", tag, dependency["url"], str(emsdk))
    run("git", "fetch", "--tags", "origin", cwd=emsdk)
    run("git", "checkout", "--detach", tag, cwd=emsdk)
    launcher = emsdk / ("emsdk.bat" if platform.system() == "Windows" else "emsdk")
    environment = os.environ.copy()
    environment["EMSDK_PYTHON"] = sys.executable
    print("+", str(launcher), "install", tag, flush=True)
    subprocess.run((str(launcher), "install", tag), cwd=emsdk,
                   env=environment, check=True)
    print("+", str(launcher), "activate", tag, flush=True)
    subprocess.run((str(launcher), "activate", tag), cwd=emsdk,
                   env=environment, check=True)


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


def bootstrap_node(lock: dict, mac_cache: Path | None = None) -> None:
    dependency = lock["dependencies"]["node"]
    system = platform.system().lower()
    machine = platform.machine().lower()
    if system == "darwin":
        platform_key = "darwin-arm64" if machine in ("arm64", "aarch64") else "darwin-x64"
    elif system == "linux":
        platform_key = "linux-x64" if machine in ("x86_64", "amd64") else ""
    elif system == "windows":
        platform_key = "windows-x64" if machine in ("x86_64", "amd64") else ""
    else:
        platform_key = ""
    if platform_key not in dependency["archives"]:
        raise RuntimeError(f"Node bootstrap does not support {system}/{machine}")
    archive_info = dependency["archives"][platform_key]
    version = dependency["version"]
    node_platform = "win-x64" if platform_key == "windows-x64" else platform_key
    filename = f"node-v{version}-{node_platform}.{archive_info['extension']}"
    archive = DEPS / "downloads" / filename
    verified = None
    if mac_cache is not None:
        if platform_key != "darwin-arm64":
            raise ValueError("Mac Node seed requires Darwin ARM64")
        verified = io.BytesIO(mac_node_seed(lock, mac_cache))
    else:
        download(f"https://nodejs.org/dist/v{version}/{filename}", archive, archive_info["sha256"])
    destination = DEPS / "node"
    marker = destination / ".canvas-poc-version"
    if verified is None and marker.exists() and marker.read_text(encoding="utf-8").strip() == version:
        return
    with tempfile.TemporaryDirectory(prefix="canvas-poc01-node-", dir=DEPS if verified else None) as temporary:
        extracted = Path(temporary)
        if archive_info["extension"] == "zip":
            with zipfile.ZipFile(archive) as source:
                source.extractall(extracted)
        else:
            with tarfile.open(archive, "r:gz", fileobj=verified) as source:
                source.extractall(extracted)
        children = list(extracted.iterdir())
        if len(children) != 1 or not children[0].is_dir():
            raise RuntimeError("unexpected Node archive layout")
        if destination.exists():
            shutil.rmtree(destination)
        shutil.move(str(children[0]), destination)
    marker.write_text(version + "\n", encoding="utf-8")


def bootstrap_windows_llvm(lock: dict) -> None:
    if platform.system() != "Windows":
        raise RuntimeError("--windows-llvm must run on Windows")
    dependency = lock["dependencies"]["windows_llvm"]
    installer = DEPS / "downloads" / f"LLVM-{dependency['version']}-win64.exe"
    download(dependency["url"], installer, dependency["sha256"])
    print(f"Verified installer: {installer}")
    print("Installation is intentionally explicit; CI invokes the verified installer silently.")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--core", action="store_true", help="Fetch test/header dependencies")
    parser.add_argument("--skia", action="store_true", help="Fetch the pinned Skia checkout")
    parser.add_argument(
        "--font-only", action="store_true",
        help="Fetch and verify pinned Latin and CJK font fixtures",
    )
    parser.add_argument("--skia-archive", action="store_true", help="Use gh API archive fallback for Skia")
    parser.add_argument("--sync-skia", action="store_true", help="Also run Skia tools/git-sync-deps")
    parser.add_argument("--web", action="store_true", help="Install and activate pinned emsdk")
    parser.add_argument("--node", action="store_true", help="Install pinned Node into .deps/node")
    parser.add_argument("--mac-node-seed", type=Path, help="Populate Mac ARM64 Node cache, or use it with --node")
    parser.add_argument("--check-mac-node-seed", type=Path, help="Verify Mac ARM64 Node cache offline and exit")
    parser.add_argument("--windows-llvm", action="store_true", help="Download and verify LLVM on Windows")
    parser.add_argument(
        "--semantic-codec", action="store_true",
        help="Build and install the pinned Abseil/Protobuf semantic codec toolchain",
    )
    parser.add_argument(
        "--homebrew-protoc", action="store_true",
        help="Copy the locked-version Homebrew protoc into the semantic toolchain (macOS)",
    )
    parser.add_argument(
        "--github-api-archives",
        action="store_true",
        help="Use gh API source archives for core deps when HTTPS Git is blocked",
    )
    parser.add_argument(
        "--raw-core-fallback",
        action="store_true",
        help="Use immutable raw GitHub files for header/source-only core deps",
    )
    args = parser.parse_args()
    lock = json.loads(LOCK_PATH.read_text(encoding="utf-8"))
    if args.check_mac_node_seed or (args.mac_node_seed and not args.node):
        mac_node_seed(lock, args.check_mac_node_seed or args.mac_node_seed, offline=bool(args.check_mac_node_seed))
        return 0
    if not any((args.core, args.skia, args.skia_archive, args.font_only, args.sync_skia, args.web, args.node, args.windows_llvm, args.semantic_codec, args.homebrew_protoc)):
        args.core = True
    DEPS.mkdir(parents=True, exist_ok=True)
    if args.core:
        bootstrap_core(lock, args.github_api_archives, args.raw_core_fallback)
    if args.skia_archive:
        bootstrap_skia_archive(lock, args.sync_skia)
    elif args.skia or args.sync_skia:
        bootstrap_skia(lock, args.sync_skia)
    if args.font_only:
        bootstrap_font(lock)
    if args.web:
        bootstrap_web(lock)
    if args.node:
        bootstrap_node(lock, args.mac_node_seed)
    if args.windows_llvm:
        bootstrap_windows_llvm(lock)
    if args.semantic_codec:
        bootstrap_semantic(lock)
    if args.homebrew_protoc:
        bootstrap_homebrew_protoc(lock)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
