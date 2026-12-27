"""Disposable ON -> OFF launcher for the scene graph on older Apple Clang.

Used only where the compiler's own CAS probe failed. An unrecognized compile,
changed input, diagnostic or unreadable entry falls through to normal Clang.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys


def eligible(cmd, compiler, sysroot):
    if len(cmd) < 10 or Path(cmd[0]).resolve() != Path(compiler):
        return False
    opts, tail = cmd[1:-9], cmd[-9:]
    obj, source = tail[2], Path(tail[-1])
    if (tail != ["-MD", "-MT", obj, "-MF", obj + ".d", "-o", obj, "-c", str(source)]
            or not re.fullmatch(r"runtime/(scene|semantic|text)/CMakeFiles/canvas_runtime_\1\.dir/src/[\w/]+\.cpp\.o", obj)
            or not source.is_absolute() or source.suffix != ".cpp"):
        return False
    # No other arch, defines, response files, modules, PCH or plugin options.
    allowed = {"-std=c++20", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-ffp-contract=off"}
    if opts.count("-arch") != 1 or opts.count("-isysroot") != 1:
        return False
    for key, value in (("-arch", "arm64"), ("-isysroot", sysroot)):
        pos = opts.index(key)
        if opts[pos:pos+2] != [key, value]:
            return False
        del opts[pos:pos+2]
    return all(opt.startswith("-I/") or opt in allowed
               or re.fullmatch(r"-mmacosx-version-min=[.\d]+", opt) for opt in opts)


def entry(store, cmd, compiler, sysroot):
    if not eligible(cmd, compiler, sysroot):
        return None
    # Always resolve includes again, including __has_include. Clang recreates
    # the dependency file in the *new* graph, even on a hit. No old depfile.
    scan = subprocess.run([*cmd[:-4], "-Werror=date-time", "-E", "-dD", cmd[-1]], capture_output=True)
    if scan.returncode or scan.stderr or b".incbin" in scan.stdout:
        return None
    digest = hashlib.sha256(json.dumps([cmd, os.getcwd(), sorted(os.environ.items())]).encode())
    digest.update(hashlib.sha256(scan.stdout).digest())
    deps = Path(cmd[-5]).read_bytes()
    digest.update(hashlib.sha256(deps).digest())
    # Also invalidate on comment-only changes to project inputs. The system
    # headers are covered by the preprocessor and Xcode + SDK identity.
    for item in deps.replace(b"\\\n", b"").split()[1:]:
        path = Path(os.fsdecode(item))
        if not path.is_absolute() or b"\\" in item:
            return None
        if not path.is_relative_to(sysroot) and not path.is_relative_to(Path(compiler).parents[1]):
            digest.update(hashlib.sha256(path.read_bytes()).digest())
    return store / digest.hexdigest()


def launch(store, mode, compiler, sysroot, cmd):
    obj = Path(cmd[-3]) if len(cmd) >= 3 else None
    try:
        key = entry(store, cmd, compiler, sysroot)
        if key and mode == "restore":
            data = key.read_bytes()
            if len(data) > 32 and hashlib.sha256(data[32:]).digest() == data[:32]:
                obj.write_bytes(data[32:])
                print("boundary: reused")
                return 0
    except OSError:
        key = None
    if not key or mode != "save":
        return subprocess.call(cmd)
    result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.stdout:
        sys.stdout.buffer.write(result.stdout)
    elif not result.returncode:
        try:
            data = obj.read_bytes()
            key.write_bytes(hashlib.sha256(data).digest() + data)
            print("boundary: saved")
        except OSError:
            pass  # The compiler's real output and exit status still count.
    return result.returncode


if __name__ == "__main__":
    sys.exit(launch(Path(sys.argv[1]), *sys.argv[2:5], sys.argv[5:]))
