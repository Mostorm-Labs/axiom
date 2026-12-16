"""Read selected fields from the private Web SDK npm registry."""

import base64
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from tools.release.npm_publish import PACKAGE_NAME, PREVIEW_VERSION, REGISTRY, WEB_PREVIEW_TAG
from tools.release.version_identity import SEMVER


PACKAGE_VERSION = rf"{SEMVER}(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?"


def npm_read(*args):
    # npm can fall back to cached metadata on transport errors even with prefer-online.
    with tempfile.TemporaryDirectory() as cache:
        return subprocess.run(
            ["npm", *args, f"--registry={REGISTRY}", "--prefer-online", "--no-update-notifier",
             f"--cache={cache}", "--fetch-retries=0", "--fetch-timeout=20000", "--logs-max=0"],
            check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=30,
        ).stdout


def readback(version):
    if not re.fullmatch(PREVIEW_VERSION, version):
        raise ValueError("Expected X.Y.Z-web.RUN_ID.ATTEMPT")
    if not os.environ.get("NODE_AUTH_TOKEN"):
        raise ValueError("Registry credentials are unavailable")

    if not npm_read("whoami").strip():
        raise ValueError("Registry authentication returned no identity")

    package = json.loads(npm_read("view", PACKAGE_NAME, "name", "versions", "dist-tags", "--json"))
    if not isinstance(package, dict) or package.get("name") != PACKAGE_NAME:
        raise ValueError("Registry returned invalid package metadata")
    versions, tags = package.get("versions"), package.get("dist-tags")
    if (
        not isinstance(versions, list) or not versions
        or any(not isinstance(value, str) or not re.fullmatch(PACKAGE_VERSION, value) for value in versions)
        or not isinstance(tags, dict)
    ):
        raise ValueError("Registry returned invalid package versions or tags")

    selected_tags = {}
    for tag, pattern in ((WEB_PREVIEW_TAG, PREVIEW_VERSION), ("latest", SEMVER)):
        if tag in tags and (
            not isinstance(tags[tag], str) or not re.fullmatch(pattern, tags[tag]) or tags[tag] not in versions
        ):
            raise ValueError("Registry returned an invalid tag target")
        selected_tags[tag] = tags.get(tag)

    result = {"package": PACKAGE_NAME, "version": version, "tags": selected_tags}
    if version not in versions:
        return {**result, "status": "absent"}

    exact = json.loads(npm_read("view", f"{PACKAGE_NAME}@{version}",
                                "name", "version", "dist.shasum", "dist.integrity", "--json"))
    if not isinstance(exact, dict) or exact.get("name") != PACKAGE_NAME or exact.get("version") != version:
        raise ValueError("Registry returned invalid exact-version metadata")
    shasum, integrity = exact.get("dist.shasum"), exact.get("dist.integrity")
    match = re.fullmatch(r"sha512-([A-Za-z0-9+/]{86}==)", integrity) if isinstance(integrity, str) else None
    if (
        not isinstance(shasum, str) or not re.fullmatch(r"[0-9a-f]{40}", shasum)
        or not match or len(base64.b64decode(match[1], validate=True)) != 64
    ):
        raise ValueError("Registry returned invalid tarball digests")
    return {**result, "status": "present", "dist": {"shasum": shasum, "integrity": integrity}}


def main():
    try:
        result = readback(os.environ.get("PREVIEW_VERSION", ""))
    except (subprocess.SubprocessError, OSError, ValueError):
        print("Inconclusive: invalid input or registry authentication, transport, or metadata failure.")
        return 1

    report = json.dumps(result, indent=2)
    print(report)
    if summary := os.environ.get("GITHUB_STEP_SUMMARY"):
        with Path(summary).open("a", encoding="utf-8") as output:
            output.write(f"### Web preview registry readback\n\n```json\n{report}\n```\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
