"""Install the locked Linux NDK, isolating one retry of sdkmanager's ZIP failure."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

VERSION = "27.2.12479018"
ZIP_ERROR = (f"Warning: An error occurred while preparing SDK package NDK (Side by side) "
             f"{VERSION}: Error on ZipFile unknown archive.")


def install(manager, sdk, temp, version):
    if version != VERSION:
        raise ValueError("Unexpected Android NDK lock")
    package = "ndk;" + VERSION
    result = subprocess.run([manager, package], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    print(result.stdout, flush=True)
    if result.returncode:
        if result.returncode != 1 or ZIP_ERROR not in result.stdout:
            result.check_returncode()
        # Never remove a shared download or reuse a partially extracted package.
        root = Path(tempfile.mkdtemp(prefix="ndk-retry-", dir=temp))
        sdk_retry = root / "sdk"
        shutil.copytree(sdk / "licenses", sdk_retry / "licenses")
        print("Retrying the locked NDK once in an empty SDK root", flush=True)
        subprocess.run([manager, f"--sdk_root={sdk_retry}", package], check=True,
                       env=dict(os.environ, ANDROID_USER_HOME=str(root / "user"),
                                TMPDIR=str(root)))
        sdk = sdk_retry

    ndk = sdk / "ndk" / VERSION
    if (f"Pkg.Revision = {VERSION}" not in (ndk / "source.properties").read_text().splitlines()
            or not (ndk / "build/cmake/android.toolchain.cmake").is_file()):
        raise ValueError("Invalid Android NDK installation")
    return ndk


if __name__ == "__main__":
    lock = json.loads(Path("deps.lock.json").read_text())
    home = Path(os.environ["ANDROID_HOME"])
    path = install(home / "cmdline-tools/latest/bin/sdkmanager", home,
                   os.environ["RUNNER_TEMP"], lock["dependencies"]["android_ndk"]["version"])
    with open(os.environ["GITHUB_ENV"], "a") as output:
        print(f"ANDROID_NDK_HOME={path}", file=output)
