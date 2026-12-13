#!/usr/bin/env python3
"""Check that every Android ELF LOAD segment is aligned for 16 KB pages."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile


def find_readelf(explicit: str | None) -> str:
    candidates = [explicit, os.environ.get("LLVM_READELF"), shutil.which("llvm-readelf"), shutil.which("readelf")]
    for candidate in candidates:
        if candidate and Path(candidate).is_file() or candidate and shutil.which(candidate):
            return candidate
    ndk_root = os.environ.get("ANDROID_NDK_ROOT") or os.environ.get("ANDROID_NDK_HOME")
    if ndk_root:
        for path in Path(ndk_root).glob("toolchains/llvm/prebuilt/*/bin/llvm-readelf"):
            return str(path)
    raise RuntimeError("llvm-readelf/readelf not found; set LLVM_READELF or ANDROID_NDK_ROOT")


def load_alignments(readelf: str, elf: Path) -> list[int]:
    output = subprocess.run(
        [readelf, "-lW", str(elf)], check=True, text=True, capture_output=True
    ).stdout
    alignments: list[int] = []
    for line in output.splitlines():
        fields = line.split()
        if fields and fields[0] == "LOAD" and len(fields) >= 8:
            alignments.append(int(fields[-1], 0))
    if not alignments:
        raise RuntimeError(f"{elf}: no ELF LOAD segments found")
    return alignments


def inspect(readelf: str, path: Path) -> list[tuple[str, list[int]]]:
    if path.suffix.lower() not in (".apk", ".aar", ".aab"):
        return [(path.name, load_alignments(readelf, path))]
    result = []
    with zipfile.ZipFile(path) as archive, tempfile.TemporaryDirectory() as tmp:
        lib = Path(tmp) / "library.so"
        for entry in archive.infolist():
            if not entry.filename.endswith(".so"):
                continue
            # Do not extract paths from an application archive into the checkout.
            with archive.open(entry) as source, lib.open("wb") as destination:
                shutil.copyfileobj(source, destination)
            result.append((entry.filename, load_alignments(readelf, lib)))
    if not result:
        raise RuntimeError(f"{path.name}: archive contains no native libraries")
    return result


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path, help="ELF file, APK, AAR, or Android App Bundle")
    parser.add_argument("--readelf")
    args = parser.parse_args(argv)
    elf = args.elf.resolve(strict=True)
    try:
        readelf = find_readelf(args.readelf)
        failed = []
        libraries = inspect(readelf, elf)
        for name, alignments in libraries:
            values = ",".join(hex(value) for value in alignments)
            if any(alignment < 0x4000 or alignment % 0x4000 != 0 for alignment in alignments):
                failed.append(f"{name}: LOAD segment alignment is not 16 KB compatible: {values}")
            else:
                print(f"android 16 KB ELF check passed: {name} LOAD alignments={values}")
        if failed:
            raise RuntimeError("; ".join(failed))
    except (OSError, RuntimeError, subprocess.CalledProcessError, ValueError, zipfile.BadZipFile) as exc:
        print(f"android 16 KB ELF check failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
