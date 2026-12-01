#!/usr/bin/env python3
"""Sign the private XBH Demo with an existing local device key."""

import argparse
import os
from pathlib import Path
import re
import subprocess

from prepare import OEM_PACKAGE


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apksigner", type=Path, required=True)
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--keystore", type=Path, required=True)
    parser.add_argument("--alias", required=True)
    args = parser.parse_args()
    if args.output.exists() or args.output.is_symlink():
        parser.error("choose a new local output path")
    aapt = args.apksigner.with_name("aapt.exe" if os.name == "nt" else "aapt")
    manifest = subprocess.run([str(aapt), "dump", "xmltree", str(args.apk), "AndroidManifest.xml"],
                              check=True, capture_output=True, text=True).stdout
    if (f'A: package="{OEM_PACKAGE}"' not in manifest or
            not re.search(r'android:sharedUserId\([^)]*\)="android\.uid\.system"', manifest) or
            'Raw: "S65"' not in manifest):
        parser.error("the OEM key is reserved for the S65 system-UID Demo")
    for name in ("AXIOM_XBH_STORE_PASSWORD", "AXIOM_XBH_KEY_PASSWORD"):
        if not os.environ.get(name):
            parser.error(f"{name} must be set in this process environment")
    subprocess.run([
        str(args.apksigner), "sign", "--ks", str(args.keystore), "--ks-key-alias", args.alias,
        "--ks-pass", "env:AXIOM_XBH_STORE_PASSWORD", "--key-pass", "env:AXIOM_XBH_KEY_PASSWORD",
        "--v4-signing-enabled", "false", "--out", str(args.output), str(args.apk),
    ], check=True)
    subprocess.run([str(args.apksigner), "verify", "--print-certs", str(args.output)], check=True)


if __name__ == "__main__":
    main()
