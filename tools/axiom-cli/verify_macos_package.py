#!/usr/bin/env python3
"""Unpack and exercise a candidate offline without process-spawning privileges."""
import hashlib
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import zlib
from package_macos import verify_signatures


def check_png(data, width=320, height=180):
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    assert struct.unpack(">II", data[16:24]) == (width, height)
    assert data[24:29] == bytes([8, 6, 0, 0, 0]), "expected RGBA8 PNG"
    pos, compressed = 8, b""
    while pos < len(data):
        size = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + size]
        assert len(payload) == size
        assert zlib.crc32(kind + payload) & 0xffffffff == struct.unpack(">I", data[pos + 8 + size:pos + 12 + size])[0]
        if kind == b"IDAT":
            compressed += payload
        pos += 12 + size
        if kind == b"IEND":
            break
    assert pos == len(data) and compressed
    raw = zlib.decompress(compressed)
    stride, previous, pixels = width * 4, [0] * (width * 4), set()
    assert len(raw) == (stride + 1) * height
    for y in range(height):
        mode = raw[y * (stride + 1)]
        scan = raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)]
        row = []
        for i, byte in enumerate(scan):
            left = row[i - 4] if i >= 4 else 0
            up = previous[i]
            upper_left = previous[i - 4] if i >= 4 else 0
            if mode == 0:
                predict = 0
            elif mode == 1:
                predict = left
            elif mode == 2:
                predict = up
            elif mode == 3:
                predict = (left + up) // 2
            elif mode == 4:
                base = left + up - upper_left
                distances = [abs(base - left), abs(base - up), abs(base - upper_left)]
                predict = [left, up, upper_left][distances.index(min(distances))]
            else:
                raise AssertionError("invalid PNG row filter")
            row.append((byte + predict) & 255)
        pixels.update(tuple(row[i:i + 4]) for i in range(0, stride, 4))
        previous = row
    assert len(pixels) > 20, "image is blank or nearly uniform"
    return len(pixels)


def main(archive, mixed_path=None):
    archive = Path(archive).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="axiom-cli-offline-test-") as tmp:
        tmp = Path(tmp).resolve()
        subprocess.run(["/usr/bin/unzip", "-q", str(archive), "-d", str(tmp)], check=True)
        root = tmp / "axiom-cli-macos-arm64"
        metadata = json.loads((root / "CLI-MANIFEST.json").read_text())
        notice = "licenses/nlohmann-json/LICENSE.MIT"
        sdk_manifest = json.loads((root / "native-manifest.json").read_text())
        assert notice in metadata["files"] and notice in sdk_manifest["files"], "missing CLI dependency license"
        assert metadata["files"][notice] == sdk_manifest["files"][notice], "license manifest mismatch"
        for name, expected in metadata["files"].items():
            path = root / name
            assert path.resolve().is_relative_to(root)
            assert hashlib.sha256(path.read_bytes()).hexdigest() == expected, name
        for name, expected in metadata["symlinks"].items():
            path = root / name
            assert path.is_symlink() and str(path.readlink()) == expected
            assert path.resolve().is_relative_to(root)
        exe = (root / "bin/axiom").resolve()
        verify_signatures(root / "lib/axiom.framework", exe)
        print("SDK framework and CLI strict code signature verification passed")
        # Assert the sandbox really denies both network and arbitrary subprocesses.
        network = "(version 1)(allow default)(deny network*)"
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen()
            port = str(listener.getsockname()[1])
            allowed = subprocess.run(["/usr/bin/nc", "-z", "-w", "1", "127.0.0.1", port], capture_output=True)
            denied = subprocess.run(["/usr/bin/sandbox-exec", "-p", network, "/usr/bin/nc", "-z", "-w", "1", "127.0.0.1", port], capture_output=True)
            assert allowed.returncode == 0 and denied.returncode != 0, "network sandbox probe failed"
        profile = f'(version 1)(allow default)(deny network*)(deny process-exec)(allow process-exec (literal "{exe}"))'
        forbidden = subprocess.run(["/usr/bin/sandbox-exec", "-p", profile, "/usr/bin/true"], capture_output=True)
        assert forbidden.returncode != 0, "process sandbox probe failed"
        env = {"PATH": "/usr/bin:/bin", "HOME": str(tmp), "TMPDIR": str(tmp), "LANG": "C"}

        def run(*args, input_data=None, status=0):
            result = subprocess.run(["/usr/bin/sandbox-exec", "-p", profile, str(exe), "scene", *map(str, args)],
                                    input=input_data, cwd=tmp, env=env, capture_output=True)
            assert result.returncode == status, (args, result.returncode, result.stderr.decode(errors="replace"))
            if status:
                assert result.stdout == b"" and not json.loads(result.stderr)["ok"]
            return result

        source = root / "examples/scene.json"
        changes = root / "examples/changes.json"
        source_bytes = source.read_bytes()
        original = json.loads(source_bytes)
        empty = tmp / "new.json"
        run("new", "--output", empty)
        assert json.loads(empty.read_text()) == {"version": 1, "objects": []}
        run("validate", "-", "--json", input_data=source_bytes)
        # Exercise UTF-8 contents and paths without relying on CJK fonts being
        # installed or claiming that the included font can render those glyphs.
        chinese = json.loads(source_bytes)
        chinese["objects"][1]["content"] = "画布中文测试 🖌️"
        chinese_path = tmp / "中文画布.json"
        chinese_path.write_text(json.dumps(chinese, ensure_ascii=False), encoding="utf-8")
        run("validate", chinese_path, "--json")
        chinese_readback = json.loads(run("query", chinese_path, "--kind", "text", "--json").stdout)
        assert chinese_readback["objects"][0]["content"] == chinese["objects"][1]["content"]
        for kind in ("shape", "text", "roundStroke", "connector"):
            result = run("query", "-", "--kind", kind, input_data=source_bytes)
            assert len(json.loads(result.stdout)["objects"]) == 1
        edited = tmp / "changed.json"
        run("patch", source, "--changes", changes, "--output", edited)
        changed = json.loads(edited.read_bytes())
        assert changed["objects"][0]["transform"][4] == 50
        assert changed["objects"][1:] == original["objects"][1:]
        png = run("render", edited, "--bounds", "0,0,320,180", "--output", "-").stdout
        colors = check_png(png)
        image = tmp / "image.png"
        run("render", edited, "--bounds", "0,0,320,180", "--output", image)
        assert png == image.read_bytes()
        image_before = image.read_bytes()
        run("render", edited, "--bounds", "0,0,320,180", "--output", image, status=4)
        assert image.read_bytes() == image_before
        run("validate", "-", input_data=b'{"version":1,"objects":[', status=2)
        run("validate", "-", input_data=b'{"version":2,"objects":[]}', status=3)
        run("validate", tmp / "missing", status=5)
        bad = json.loads(source_bytes)
        bad["objects"][0]["kind"] = "unsupported"
        run("validate", "-", input_data=json.dumps(bad).encode(), status=2)
        bad = json.loads(source_bytes)
        bad["objects"][0]["transform"][0] = 2
        badfile = tmp / "unsupported.json"
        badfile.write_text(json.dumps(bad))
        rejected = tmp / "must-not-exist.png"
        run("render", badfile, "--bounds", "0,0,320,180", "--output", rejected, status=3)
        assert not rejected.exists()
        run("patch", edited, "--changes", changes, "--output", tmp / "conflict.json", status=4)
        assert not (tmp / "conflict.json").exists()
        before = empty.read_bytes()
        run("new", "--output", empty, status=4)
        assert empty.read_bytes() == before
        link = tmp / "symlink.json"
        link.symlink_to(empty)
        run("new", "--output", link, status=4)
        assert link.is_symlink() and empty.read_bytes() == before
        missing_font = json.loads(source_bytes)
        missing_font["objects"][1]["fontId"] = "f" * 32
        badfile.write_text(json.dumps(missing_font))
        font_error = run("render", badfile, "--bounds", "0,0,320,180", "--output", rejected, status=6)
        assert json.loads(font_error.stderr)["code"] and not rejected.exists()
        print(f"PASS: fresh extraction, network and child execution denied; five commands, pipes, errors and publication; PNG 320x180 with {colors} distinct colors")
        if mixed_path:
            mixed = json.loads(Path(mixed_path).read_bytes())
            counts = {kind: sum(x["kind"] == kind for x in mixed["objects"]) for kind in ("shape", "roundStroke")}
            assert counts == {"shape": 309, "roundStroke": 16} and len(mixed["objects"]) == 325
            source_mixed = tmp / "mixed.json"
            source_mixed.write_text(json.dumps(mixed))
            before = mixed["objects"][0]
            after = json.loads(json.dumps(before))
            after["transform"][4] += 1
            patch = tmp / "mixed-patch.json"
            patch.write_text(json.dumps([{"action": "update", "before": before, "after": after}]))
            mixed_out = tmp / "mixed-out.json"
            run("patch", source_mixed, "--changes", patch, "--output", mixed_out)
            actual = json.loads(mixed_out.read_text())
            assert actual["objects"][0] == after and actual["objects"][1:] == mixed["objects"][1:]
            rendered = run("render", mixed_out, "--bounds", "-100,-100,1200,1200", "--output", "-").stdout
            distinct = check_png(rendered, 1300, 1300)
            print(f"PASS: mixed 309 shape + 16 stroke patch/readback/render; PNG 1300x1300, {distinct} colors, sha256 {hashlib.sha256(rendered).hexdigest()}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
