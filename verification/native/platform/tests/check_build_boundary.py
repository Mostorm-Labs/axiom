#!/usr/bin/env python3
"""Verify that verification-only native targets stay outside product builds."""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from typing import NamedTuple


VERIFICATION_TARGETS = (
    "axiom_verification_platform_hooks",
    "axiom_verification_platform_host_common",
)
PRODUCTION_TARGET = "canvas_runtime_scene"


class BoundaryError(RuntimeError):
    """A verification/product build boundary is invalid."""


def run(command: list[str], *, cwd: Path) -> str:
    result = subprocess.run(
        command,
        cwd=cwd,
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    if result.returncode != 0:
        raise BoundaryError(
            f"command failed ({result.returncode}): {' '.join(command)}\n{result.stdout}"
        )
    return result.stdout


def target_names(build_dir: Path, *, ninja: str) -> str:
    return run([ninja, "-C", str(build_dir), "-t", "targets", "all"], cwd=build_dir)


class SceneCache(NamedTuple):
    directory: Path
    compiler: str
    sysroot: str


def configure(
    root: Path,
    build_dir: Path,
    *,
    cmake: str,
    verification: bool,
    build_runtime: bool,
    store: Path | SceneCache | None = None,
) -> None:
    options = [
        f"-DAXIOM_BUILD_VERIFICATION={'ON' if verification else 'OFF'}",
        "-DBUILD_TESTING=OFF",
        "-DCANVAS_BUILD_POC01=OFF",
        "-DCANVAS_BUILD_POC02=OFF",
        "-DCANVAS_BUILD_POC03=OFF",
        "-DCANVAS_BUILD_POC05=OFF",
        "-DCANVAS_BUILD_POC06=OFF",
        f"-DCANVAS_BUILD_RF01={'ON' if build_runtime else 'OFF'}",
        "-DCANVAS_RF01_BUILD_TESTS=OFF",
    ]
    if isinstance(store, SceneCache):
        launcher = [sys.executable, "-I", str(root / "tools/ci/boundary_compile.py"), str(store.directory),
                    "save" if verification else "restore", store.compiler, store.sysroot]
        options.append("-DCMAKE_CXX_COMPILER_LAUNCHER=" + ";".join(launcher))
    elif store:
        options.append("-DCMAKE_CXX_FLAGS=-fdepscan=inline -Xclang=-fcache-compile-job "
                       f"-Xclang=-fcas-path -Xclang={store} -Rcompile-job-cache")
    run([cmake, "-S", str(root), "-B", str(build_dir), "-G", "Ninja", *options], cwd=root)


def assert_header_boundary(root: Path) -> None:
    source_roots = (root / "runtime", root / "docs/api")
    forbidden = ("axiom/verification/", "AXIOM_BUILD_VERIFICATION")
    for source_root in source_roots:
        for path in source_root.rglob("*"):
            if not path.is_file() or path.suffix not in {".h", ".hpp", ".c", ".cc", ".cpp", ".cmake"}:
                continue
            text = path.read_text(encoding="utf-8")
            for marker in forbidden:
                if marker in text:
                    raise BoundaryError(f"product source references verification marker: {path}")


def local_store(root: Path, temp: Path) -> Path | SceneCache | None:
    # A different CWD changes the compiler key. Reuse only verified compiler
    # outputs. Each CMake/Ninja graph, generated file and depfile is fresh.
    if (sys.platform != "darwin" or os.getenv("AXIOM_PR_BOUNDARY_CACHE") != "1"
            or os.getenv("GITHUB_EVENT_NAME") != "pull_request"
            or any(os.getenv(var) for var in ("CXX", "CXXFLAGS", "CMAKE_TOOLCHAIN_FILE", "CMAKE_CXX_COMPILER_LAUNCHER"))
            or any(char.isspace() for char in str(temp))):
        return None
    sys.path.insert(0, str(root))
    try:
        from tools.ci import apple_build
        info = apple_build.fingerprint("macos-arm64")
        with tempfile.TemporaryDirectory(dir=temp) as probe:
            if apple_build.supported(info, Path(probe) / "cas", Path(probe)):
                return temp / "clang-cas"
        if (info["clang"].startswith("Apple clang version")
                and (root / "tools/ci/boundary_compile.py").is_file()):
            store = temp / apple_build.key(info)
            store.mkdir()
            return SceneCache(store, info["compiler"], info["sysroot"])
    except (OSError, subprocess.SubprocessError):
        pass  # Unavailable probe. Run both ordinary cold builds.
    finally:
        sys.path.pop(0)
    return None


def check(root: Path, *, cmake: str, ninja: str, keep: Path | None) -> dict[str, object]:
    assert_header_boundary(root)
    temp_root = Path(tempfile.mkdtemp(prefix="axiom-g0-08-boundary-", dir=keep))
    try:
        store = local_store(root, temp_root) if keep is None else None
        for enabled, label in ((True, "on"), (False, "off")):
            build_dir = temp_root / ("build" if store else label)
            build_dir.mkdir()  # fresh even when the previous graph used this path
            start = time.monotonic()
            configure(root, build_dir, cmake=cmake, verification=enabled, build_runtime=True, store=store)
            names = target_names(build_dir, ninja=ninja)
            wrong = [name for name in VERIFICATION_TARGETS if (name in names) != enabled]
            if wrong:
                raise BoundaryError(f"target boundary failed: verification={label}, unexpected={wrong}")
            ready = time.monotonic()
            log = run([cmake, "--build", str(build_dir), "--target", PRODUCTION_TARGET], cwd=root)
            query = run([ninja, "-C", str(build_dir), "-t", "query", PRODUCTION_TARGET], cwd=build_dir)
            if any(target in query for target in VERIFICATION_TARGETS):
                raise BoundaryError("production target query contains a verification target")
            print(f"boundary {label}: configure={ready-start:.2f}s build={time.monotonic()-ready:.2f}s "
                  f"Clang hits={log.count('[-Rcompile-job-cache-hit]')} "
                  f"misses={log.count('[-Rcompile-job-cache-miss]')} "
                  f"scene saved={log.count('boundary: saved')} reused={log.count('boundary: reused')}", flush=True)
            if store:
                shutil.rmtree(build_dir)

        return {
            "verification_on_targets": list(VERIFICATION_TARGETS),
            "verification_off_targets": [],
            "production_target_built": PRODUCTION_TARGET,
            "product_dependency_query_contains_verification": False,
        }
    finally:
        if keep is None:
            shutil.rmtree(temp_root, ignore_errors=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--cmake", default=os.environ.get("CMAKE", "cmake"))
    parser.add_argument("--ninja", default=os.environ.get("NINJA", "ninja"))
    parser.add_argument("--keep-build", type=Path)
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()
    try:
        result = check(args.root.resolve(), cmake=args.cmake, ninja=args.ninja, keep=args.keep_build)
    except (BoundaryError, OSError) as exc:
        print(f"build boundary validation failed: {exc}")
        return 1
    rendered = json.dumps(result, sort_keys=True, separators=(",", ":"))
    if args.json:
        args.json.write_text(rendered + "\n", encoding="utf-8")
    print("build boundary: valid")
    print(rendered)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
