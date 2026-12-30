"""Bind local staged packages to producer digests and verify their manifests.

Run only in a private staging directory after artifact and producer evidence
have been authenticated. Platform signature checks remain independent gates.
"""
import hashlib
from pathlib import Path
import re

from tools.release.consumer_package import NATIVE_SDK_PAYLOADS, verify_release
from tools.release.version_identity import identity

EXPECTED = {"axiom-sdk-windows.zip", "axiom-sdk-js.zip", "axiom-demo-windows.zip",
            "axiom-demo-web.zip", "axiom-font-assets.zip"} | {
                "axiom-sdk-" + target + ".zip" for target in NATIVE_SDK_PAYLOADS}


def verify(directory, digests, revision, version, build_number):
    root = Path(directory)
    if (not root.is_dir() or root.is_symlink() or not re.fullmatch(r"[0-9a-f]{40}", revision)
            or type(build_number) is not int or build_number < 1 or not isinstance(digests, dict)
            or set(digests) != EXPECTED):
        raise ValueError("Invalid package scope or source")
    build = identity(version, build_number)
    for name in ("SHA256SUMS", "release.json"):
        path = root / name
        if path.exists() or path.is_symlink():
            raise ValueError("Release metadata path already exists")

    def check():
        if {p.name for p in root.glob("*.zip")} != EXPECTED:
            raise ValueError("Unexpected package files")
        for name, digest in digests.items():
            path = root / name
            if (not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest)
                    or path.is_symlink() or not path.is_file()):
                raise ValueError("Invalid package path or digest")
            with path.open("rb") as stream:
                actual = hashlib.file_digest(stream, "sha256").hexdigest()
            if actual != digest:
                raise ValueError("Package bytes differ from producer evidence")

    check()
    verify_release(root, revision, build)
    check()
