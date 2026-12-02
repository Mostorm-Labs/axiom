"""Write shareable mixed benchmark snapshots and their external font/PNG resources."""
import argparse
import binascii
import gzip
import hashlib
import json
import shutil
import struct
import subprocess
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
PACKAGED = Path(__file__).resolve().parent / "fixtures"
FONT = ROOT / "assets/fonts/imported/Excalifont"


def checkerboard():
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", binascii.crc32(tag + data))

    scanlines = bytearray()
    for y in range(16):
        scanlines.append(0)
        for x in range(16):
            light = (x // 4 + y // 4) % 2
            scanlines.extend((237, 151, 61) if light else (71, 55, 127))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 16, 16, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(scanlines))) + chunk(b"IEND", b""))


def generate(binary, output, count):
    folder = output / f"mixed-{count}"
    folder.mkdir(parents=True, exist_ok=True)
    font = "Excalifont-Regular.ttf"
    shutil.copyfile(FONT / font, folder / font)
    shutil.copyfile(FONT / "OFL.txt", folder / "OFL.txt")
    (folder / "checker.png").write_bytes(checkerboard())
    resources = []
    for file, mime in [(font, "font/ttf"), ("checker.png", "image/png")]:
        data = (folder / file).read_bytes()
        resources.append(dict(file=file, mime=mime, bytes=len(data), sha256=hashlib.sha256(data).hexdigest()))
    (folder / "resources.json").write_text(json.dumps(resources))
    subprocess.run([binary, str(count), folder], check=True)
    data = (folder / "fixture.axsnap").read_bytes()
    meta_path = folder / "fixture.json"
    meta = json.loads(meta_path.read_text())
    meta["snapshot_sha256"] = hashlib.sha256(data).hexdigest()
    (folder / "fixture.axsnap.gz").write_bytes(gzip.compress(data, mtime=0))
    meta_path.write_text(json.dumps(meta, indent=2) + "\n")
    print(folder, meta["snapshot_sha256"], flush=True)


def materialize(output, count):
    src = PACKAGED / f"mixed-{count}"
    dst = output / src.name
    meta = json.loads((src / "fixture.json").read_text())
    compressed = (src / "fixture.axsnap.gz").read_bytes()
    snapshot = gzip.decompress(compressed)
    if hashlib.sha256(snapshot).hexdigest() != meta["snapshot_sha256"] or meta["objects"] != count:
        raise ValueError(f"snapshot integrity check failed for {src}")
    resources = []
    for resource in meta["resources"]:
        file = src / resource["file"]
        data = file.read_bytes()
        if len(data) != resource["bytes"] or hashlib.sha256(data).hexdigest() != resource["sha256"]:
            raise ValueError(f"resource integrity check failed for {file}")
        resources.append((file.name, data))
        resource["file"] = file.name
    if dst.resolve() == src:
        raise ValueError("choose an output directory outside the packaged fixtures")
    dst.mkdir(parents=True, exist_ok=True)
    (dst / "fixture.axsnap.gz").write_bytes(compressed)
    (dst / "fixture.axsnap").write_bytes(snapshot)
    for name, data in resources:
        (dst / name).write_bytes(data)
    shutil.copyfile(FONT / "OFL.txt", dst / "OFL.txt")
    (dst / "fixture.json").write_text(json.dumps(meta, indent=2) + "\n")
    print(dst, meta["snapshot_sha256"], flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--binary", type=Path, help="generate with this native fixture target")
    mode.add_argument("--materialize", action="store_true", help="copy and verify a packaged fixture")
    parser.add_argument("output", type=Path)
    parser.add_argument("counts", type=int, nargs="+")
    options = parser.parse_args()
    for count in options.counts:
        if options.materialize:
            materialize(options.output, count)
        else:
            generate(options.binary.resolve(), options.output, count)
