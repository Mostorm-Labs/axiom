#!/usr/bin/env python3
"""Assemble a relocatable local candidate from an installed Native SDK."""
import argparse
import hashlib
import json
import shutil
import subprocess
import tempfile
from pathlib import Path


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--sdk", type=Path, required=True)
    p.add_argument("--cli", type=Path, required=True)
    p.add_argument("--cli-revision", required=True)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    sdk = a.sdk.resolve()
    manifest = json.loads((sdk / "native-manifest.json").read_text())
    version = json.loads((sdk / "share/axiom-native/version.json").read_text())
    if manifest["target"] != "macos-arm64" or manifest["sdk_version"] != version["displayVersion"]:
        raise ValueError("SDK target/version mismatch")
    for name, expected in manifest["files"].items():
        path = sdk / name
        if not path.resolve().is_relative_to(sdk) or digest(path) != expected:
            raise ValueError("SDK manifest mismatch: " + name)
    cli = a.cli.resolve()
    if subprocess.check_output(["/usr/bin/lipo", "-archs", str(cli)], text=True).strip() != "arm64":
        raise ValueError("CLI is not arm64")
    deployment = subprocess.check_output(["/usr/bin/xcrun", "vtool", "-show-build", str(cli)], text=True)
    if "minos 15.0" not in deployment:
        raise ValueError("CLI does not target macOS 15.0")
    repo = Path(__file__).resolve().parent
    output = a.output.resolve()
    if output.exists():
        raise FileExistsError(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="axiom-cli-package-") as tmp:
        root = Path(tmp).resolve() / "axiom-cli-macos-arm64"
        root.mkdir()
        for name in ("include", "lib", "licenses", "share"):
            shutil.copytree(sdk / name, root / name, symlinks=True)
        shutil.copy2(sdk / "native-manifest.json", root / "native-manifest.json")
        (root / "bin").mkdir()
        shutil.copy2(cli, root / "bin/axiom")
        for name in ("README.md", "README.zh-CN.md"):
            shutil.copy2(repo / name, root / name)
        shutil.copytree(repo / "examples", root / "examples")
        files = {str(x.relative_to(root)): digest(x) for x in sorted(root.rglob("*")) if x.is_file() and not x.is_symlink()}
        links = {str(x.relative_to(root)): str(x.readlink()) for x in sorted(root.rglob("*")) if x.is_symlink()}
        for name, target in links.items():
            if Path(target).is_absolute() or not (root / name).resolve().is_relative_to(root):
                raise ValueError("unsafe package symlink: " + name)
        metadata = {"format": "axiom-cli-local-candidate-v1", "target": "macos-arm64", "minimum_macos": "15.0",
                    "sdk_version": version["displayVersion"], "sdk_revision": manifest["source_revision"],
                    "sdk_dirty": manifest["dirty"], "sdk_qualification": manifest["qualification"],
                    "cli_revision": a.cli_revision, "files": files, "symlinks": links}
        (root / "CLI-MANIFEST.json").write_text(json.dumps(metadata, indent=2, ensure_ascii=False) + "\n")
        subprocess.run(["/usr/bin/zip", "-q", "-r", "-y", "-X", str(output), root.name], cwd=tmp, check=True)
    checksum = digest(output)
    output.with_name(output.name + ".sha256").write_text(f"{checksum}  {output.name}\n")
    print(f"{checksum}  {output}")


if __name__ == "__main__":
    main()
