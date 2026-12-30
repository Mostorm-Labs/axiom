"""Bind the PR-only Android preview executable to its checkout and run it on the emulator."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from tools.ci import targets


def digest(path):
    with path.open('rb') as data:
        return hashlib.file_digest(data, 'sha256').hexdigest()


def record(executable, directory, identity):
    executable, directory = Path(executable), Path(directory)
    if executable.is_symlink() or not executable.is_file() or directory.exists() or directory.is_symlink():
        raise ValueError('Unexpected preview producer paths')
    directory.mkdir(parents=True, mode=0o700)
    target = directory / 'axiom_android_preview_tests'
    shutil.copyfile(executable, target)
    manifest = {'format':'axiom-pr-android-preview-v1', 'source':identity, 'sha256':digest(target)}
    (directory / 'manifest.json').write_text(json.dumps(manifest, sort_keys=True))


def verify(directory, identity):
    directory = Path(directory)
    binary, manifest_path = directory / 'axiom_android_preview_tests', directory / 'manifest.json'
    if (directory.is_symlink() or not directory.is_dir() or binary.is_symlink() or manifest_path.is_symlink()
            or not binary.is_file() or not manifest_path.is_file()
            or {p.name for p in directory.iterdir()} != {binary.name, manifest_path.name}):
        raise ValueError('Unexpected preview artifact')
    manifest = json.loads(manifest_path.read_text())
    if manifest != {'format':'axiom-pr-android-preview-v1', 'source':identity, 'sha256':digest(binary)}:
        raise ValueError('Preview artifact does not match this PR attempt')
    return binary


def execute(directory, identity, runner=subprocess.run):
    binary = verify(directory, identity)
    remote = '/data/local/tmp/axiom-preview-' + identity['run'] + '-' + str(identity['attempt'])
    runner(['adb', 'push', str(binary), remote], check=True)
    try:
        runner(['adb', 'shell', 'chmod', '755', remote], check=True)
        result = runner(['adb', 'shell', remote], check=True, capture_output=True, text=True)
        if 'AXIOM_ANDROID_PREVIEW_OK' not in result.stdout.splitlines():
            raise ValueError('Android preview test did not report success')
    finally:
        runner(['adb', 'shell', 'rm', '-f', remote], check=True)


if __name__ == '__main__':
    identity = targets.identity(os.environ)
    if sys.argv[1] == 'record' and len(sys.argv) == 4:
        record(sys.argv[2], sys.argv[3], identity)
    elif sys.argv[1] == 'run' and len(sys.argv) == 3:
        execute(sys.argv[2], identity)
    else:
        raise SystemExit('usage: android_preview record EXE DIR | run DIR')
