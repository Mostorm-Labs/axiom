#!/usr/bin/env python3
"""Generate disposable certificates and exercise the native loopback TLS test."""
import pathlib
import subprocess
import sys
import tempfile

binary = pathlib.Path(sys.argv[1]).resolve()
openssl = sys.argv[2] if len(sys.argv) > 2 else "openssl"
with tempfile.TemporaryDirectory(prefix="axiom-trust-test-") as directory:
    for name in ("server", "a", "b", "unknown", "rotated", "wrong-eku"):
        usage = "serverAuth" if name in ("server", "wrong-eku") else "clientAuth"
        subprocess.run([
            openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
            "-subj", "/CN=" + name, "-addext", "basicConstraints=critical,CA:FALSE",
            "-addext", "extendedKeyUsage=" + usage,
            "-keyout", directory + "/" + name + ".key", "-out", directory + "/" + name + ".crt",
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run([
        openssl, "x509", "-in", directory + "/a.crt", "-signkey", directory + "/a.key",
        "-days", "0", "-out", directory + "/expired.crt",
    ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run([binary, directory], check=True)
