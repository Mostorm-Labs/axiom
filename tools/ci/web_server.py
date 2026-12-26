"""Exercise the staged Demo server with an offline installation of this run's Web SDK."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from tools.ci.test_mcp_sdk import extract_verified
from tools.ci.web_receipt import verify
from tools.release.demo_package import stage_web_demo
from verification.sdk_js.test_server import verify_entry

ROOT = Path(__file__).resolve().parents[2]


def check(archive):
    env = os.environ
    verify(archive, env["WEB_RECEIPT"], env["GITHUB_RUN_ID"], env["GITHUB_SHA"], int(env["GITHUB_RUN_ATTEMPT"]))
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        sdk = root / "sdk"
        metadata = extract_verified(archive, env["GITHUB_SHA"], sdk)
        subprocess.run(["npm", "pack", "--offline", "--ignore-scripts", "--pack-destination", root],
                       cwd=sdk, check=True)
        tarball, = root.glob("*.tgz")
        (root / "package.json").write_text('{"private":true}')
        subprocess.run(["npm", "install", "--offline", "--ignore-scripts", "--no-audit", "--no-fund", tarball],
                       cwd=root, check=True)
        installed = root / "node_modules/@mostorm/axiom"
        if json.loads((installed / "package.json").read_text()) != metadata:
            raise ValueError("Installed Web metadata changed")
        stage_web_demo(ROOT, installed, root / "demo")
        verify_entry(root / "demo", "index.html", script=root / "demo/serve.py")
    with open(env["GITHUB_OUTPUT"], "a") as output:
        print("verified=" + env["WEB_RECEIPT"], file=output)


if __name__ == "__main__":
    check(Path(sys.argv[1]))
