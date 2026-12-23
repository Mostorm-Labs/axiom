#!/usr/bin/env python3
"""Assemble a relocatable local candidate from an installed Native SDK."""
import argparse
import hashlib
import json
import os
import shutil
import stat
import subprocess
import tempfile
from pathlib import Path


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_signatures(framework, cli):
    for label, path in (("framework", framework), ("CLI", cli)):
        result = subprocess.run(["/usr/bin/codesign", "--verify", "--strict", "--all-architectures", str(path)],
                                capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(f"strict codesign failed for {label}: {result.stderr.strip()}")


def inventory(root):
    result = {}
    for path in sorted(root.rglob("*")):
        name = str(path.relative_to(root))
        mode = stat.S_IMODE(path.lstat().st_mode)
        if path.is_symlink():
            target = path.readlink()
            if target.is_absolute() or not path.resolve().is_relative_to(root.resolve()):
                raise ValueError("unsafe framework symlink: " + name)
            result[name] = ("link", str(target))
        elif path.is_dir():
            result[name] = ("directory", mode)
        elif path.is_file():
            result[name] = ("file", mode, digest(path))
        else:
            raise ValueError("unsupported framework entry: " + name)
    return result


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
    # The CLI compiles the locked header-only JSON library into its binary.
    # Requiring its notice in the SDK manifest ensures it survives staging and
    # participates in both the SDK and CLI package hash checks.
    notice = "licenses/nlohmann-json/LICENSE.MIT"
    if notice not in manifest["files"]:
        raise ValueError("SDK manifest missing CLI dependency license: " + notice)
    for name, expected in manifest["files"].items():
        path = sdk / name
        if not path.resolve().is_relative_to(sdk) or digest(path) != expected:
            raise ValueError("SDK manifest mismatch: " + name)
    cli = a.cli.resolve()
    framework = sdk / "lib/axiom.framework"
    verify_signatures(framework, cli)
    original_framework = inventory(framework)
    cli_hash = digest(cli)
    cli_mode = stat.S_IMODE(cli.stat().st_mode)
    if not cli_mode & 0o111:
        raise ValueError("CLI is not executable")
    if subprocess.check_output(["/usr/bin/lipo", "-archs", str(cli)], text=True).strip() != "arm64":
        raise ValueError("CLI is not arm64")
    deployment = subprocess.check_output(["/usr/bin/xcrun", "vtool", "-show-build", str(cli)], text=True)
    if "minos 15.0" not in deployment:
        raise ValueError("CLI does not target macOS 15.0")
    repo = Path(__file__).resolve().parent
    output = a.output.absolute()
    checksum_output = output.with_name(output.name + ".sha256")
    if os.path.lexists(output) or os.path.lexists(checksum_output):
        raise FileExistsError(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    # Stage on the target filesystem so final publication uses a no-replace link.
    with tempfile.TemporaryDirectory(prefix=".axiom-cli-package-", dir=output.parent) as tmp:
        root = Path(tmp).resolve() / "axiom-cli-macos-arm64"
        root.mkdir()
        for name in ("include", "lib", "licenses", "share"):
            shutil.copytree(sdk / name, root / name, symlinks=True)
        shutil.copy2(sdk / "native-manifest.json", root / "native-manifest.json")
        (root / "bin").mkdir()
        shutil.copy2(cli, root / "bin/axiom")
        if (inventory(root / "lib/axiom.framework") != original_framework or digest(root / "bin/axiom") != cli_hash
                or stat.S_IMODE((root / "bin/axiom").stat().st_mode) != cli_mode):
            raise ValueError("copy changed SDK framework or CLI")
        verify_signatures(root / "lib/axiom.framework", root / "bin/axiom")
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
        staged_archive = Path(tmp) / "candidate.zip"
        subprocess.run(["/usr/bin/zip", "-q", "-r", "-y", "-X", str(staged_archive), root.name], cwd=tmp, check=True)
        extracted = Path(tmp) / "extracted"
        extracted.mkdir()
        subprocess.run(["/usr/bin/unzip", "-q", str(staged_archive), "-d", str(extracted)], check=True)
        extracted_root = extracted / root.name
        if (inventory(extracted_root / "lib/axiom.framework") != original_framework or digest(extracted_root / "bin/axiom") != cli_hash
                or stat.S_IMODE((extracted_root / "bin/axiom").stat().st_mode) != cli_mode):
            raise ValueError("archive changed SDK framework or CLI")
        verify_signatures(extracted_root / "lib/axiom.framework", extracted_root / "bin/axiom")
        checksum = digest(staged_archive)
        staged_checksum = Path(tmp) / "candidate.sha256"
        staged_checksum.write_text(f"{checksum}  {output.name}\n")
        os.link(staged_archive, output)
        try:
            os.link(staged_checksum, checksum_output)
        except BaseException:
            # Remove only the archive link created by this invocation.
            if os.path.samestat(os.stat(staged_archive), os.stat(output)):
                output.unlink()
            raise
    print(f"{checksum}  {output}")


if __name__ == "__main__":
    main()
