"""Assemble one portable verification kit. Never publish or modify an SDK package."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))
from tools.release.native_package import source_identity, validate_install
from tools.release.preview_package import copy_file, package_tree, sha256


def verify_sdk(root, target):
    if (root / "native-manifest.json").exists():
        info = json.loads((root / "native-manifest.json").read_text(encoding="utf-8"))
        validate_install(root, target, info["version"], info["source_revision"])
        return info
    info = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
    if target != "windows-x64" or info["kind"] != "windows-sdk":
        raise ValueError("Expected the extracted Windows SDK or a native SDK install")
    actual = {file.relative_to(root).as_posix(): sha256(file) for file in root.rglob("*")
              if file.is_file() and file != root / "manifest.json"}
    if actual != info["files"]:
        raise ValueError("Windows SDK hash mismatch")
    return info


def compile_windows(app, sdk, zig):
    source = HERE / "windows" / "main.cpp"
    includes = [sdk / "include", ROOT / ".deps/nlohmann-json/single_include"]
    inputs = [source, sdk / "lib/axiom.lib"]
    defines = ["UNICODE", "_UNICODE", "WINVER=0x0A00", "NTDDI_VERSION=0x0A000006"]
    header = (sdk / "include/axiom/api.h").read_text(encoding="utf-8")
    if "AXIOM_EVENT_INK_PREVIEW" in header:
        defines.append("AXIOM_SOAK_PREVIEW_EVENTS")
    if "axiom_windows_ink_begin" in header:
        defines.append("AXIOM_SOAK_INK_SCOPE")
    libs = ["user32", "gdi32", "dwmapi", "psapi", "pdh"]
    exe = app / "AxiomInkSoak.exe"
    if zig:
        zig = zig.resolve(strict=True)
        cmd = [zig, "c++", "-target", "x86_64-windows-gnu", "-std=c++20", "-Os", "-s",
               "-Wall", "-Wextra", "-Werror", "-municode", *("-D"+f for f in defines),
               *("-I"+str(p) for p in includes), *inputs, *("-l"+lib for lib in libs), "-o", exe]
        notices = app / "licenses/toolchain"
        copy_file(zig.parent / "LICENSE", notices / "zig.txt")
        copy_file(zig.parent / "lib/libc/mingw/COPYING", notices / "mingw.txt")
        for name in ("libcxx", "libcxxabi", "libunwind"):
            copy_file(zig.parent / "lib" / name / "LICENSE.TXT", notices / (name+".txt"))
    else:
        cmd = ["cl", "/nologo", "/std:c++20", "/utf-8", "/O2", "/MT", "/EHsc", "/D_WIN32_WINNT=0x0A00",
               *("/D"+f for f in defines), *("/I"+str(p) for p in includes), *inputs,
               *(lib+".lib" for lib in libs), "/Fe:"+str(exe), "/link", "/MACHINE:X64"]
    with tempfile.TemporaryDirectory() as build:
        subprocess.run(cmd, cwd=build, check=True)
    copy_file(sdk / "bin/axiom.dll", app / "axiom.dll")
    icu = "assets/icudtl.dat" if (sdk / "native-manifest.json").exists() else "bin/share/axiom/icudtl.dat"
    copy_file(sdk / icu, app / "icudtl.dat")


def bundle(args):
    sdk = args.sdk.resolve(strict=True)
    platform = "android" if args.apk else "windows"
    info = verify_sdk(sdk, "android-arm64-v8a" if args.apk else "windows-x64")
    revision, dirty = source_identity(ROOT)
    with tempfile.TemporaryDirectory() as work:
        stage = Path(work) / "kit"
        app = stage / platform
        required = ["run.py", "report.py", "board_driver.py", "README.md", "board/README.md"]
        for item in required:
            copy_file(HERE / item, stage / item)
        shutil.copytree(sdk / "licenses", app / "licenses")
        if args.apk:
            with zipfile.ZipFile(args.apk) as apk:
                if apk.testzip() or "lib/arm64-v8a/libaxiom_android_jni.so" not in apk.namelist():
                    raise ValueError("Expected an arm64 Axiom probe APK")
                if hashlib.sha256(apk.read("lib/arm64-v8a/libaxiom.so")).hexdigest() != info["files"]["lib/libaxiom.so"]:
                    raise ValueError("APK does not contain the verified SDK bytes")
            copy_file(args.apk, app / "AxiomInkSoak.apk")
            required.append("android/AxiomInkSoak.apk")
        else:
            compile_windows(app, sdk, args.zig)
            required += ["windows/AxiomInkSoak.exe", "windows/axiom.dll", "windows/icudtl.dat"]
        build = dict(platform=platform, sdk=info["sdk_version"], revision=info["source_revision"],
                     probeRevision=revision, probeDirty=dirty)
        (stage / "build-info.json").write_text(json.dumps(build, indent=2), encoding="utf-8")
        package_tree(stage, args.output, required, revision, f"ink-soak-{platform}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=Path, help="extracted Windows SDK or native SDK install")
    parser.add_argument("--output", required=True, type=Path, help="new .zip path")
    parser.add_argument("--zig", type=Path, help="Zig for Windows cross-build; defaults to MSVC")
    parser.add_argument("--apk", type=Path, help="package this Android verification APK instead of Windows")
    bundle(parser.parse_args())
