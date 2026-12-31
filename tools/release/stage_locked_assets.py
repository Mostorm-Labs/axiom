"""Stage only locked binary release assets for the existing Semantic/Skia resolvers.
The checkout token goes to api.github.com, never to a redirected download URL.
"""
import hashlib
import http.client
import stat
import tempfile
from functools import lru_cache
import json
import os
from pathlib import Path
import shutil
import sys
import time
import urllib.error
import urllib.request

REPO = Path(__file__).resolve().parents[2]
API = 'https://api.github.com/repos/Mostorm-Labs/axiom/releases/'


def transfer(url, path=None, size=None):
    """Resume only a verified byte range of the same immutable asset ID.

    The locked SDK resolvers still verify the resulting archive hashes.
    Never log signed redirects or forward the API token to the asset host.
    """
    partial = path.with_name(path.name + '.partial') if path else None
    for attempt in range(12):
        offset = partial.stat().st_size if partial and partial.exists() else 0
        try:
            req = urllib.request.Request(url)
            req.add_unredirected_header('Authorization', 'Bearer ' + os.environ['READ_TOKEN'])
            req.add_header('Accept', 'application/octet-stream' if path else 'application/vnd.github+json')
            if offset:
                req.add_header('Range', f'bytes={offset}-')
            with urllib.request.urlopen(req, timeout=60) as source:
                if not path:
                    return json.load(source)
                if source.status == 206:
                    if source.headers.get('Content-Range') != f'bytes {offset}-{size-1}/{size}':
                        raise RuntimeError('Unexpected release asset range')
                elif source.status == 200:
                    offset = 0  # Server ignored Range. Do not append a second full archive.
                else:
                    raise RuntimeError('Unexpected release asset response')
                with partial.open('ab' if offset else 'wb') as dest:
                    shutil.copyfileobj(source, dest, length=64 * 1024)
                if partial.stat().st_size > size:
                    raise RuntimeError('Oversized release asset')
                if partial.stat().st_size != size:
                    raise OSError('Incomplete download')
                partial.replace(path)
                return
        except (OSError, http.client.HTTPException, json.JSONDecodeError) as exc:
            if isinstance(exc, urllib.error.HTTPError) and exc.code not in (408,429,500,502,503,504):
                raise RuntimeError(f'Release API HTTP {exc.code}') from None
            if attempt == 11:
                raise RuntimeError('Release API retry limit reached') from None
            print(f'Transfer interrupted ({type(exc).__name__}), retry {attempt + 1}/11', flush=True)
            time.sleep(min(30, 2 ** (attempt + 1)))


@lru_cache(maxsize=None)
def release_assets(tag):
    # Refresh authorization once per tag and process, even on a warm machine.
    return transfer(API + 'tags/' + tag)['assets']


def trusted_cache():
    # rn-execute exports the verified runner ID before staging native dependencies.
    runner = os.getenv('RUNNER_NAME')
    native_03 = (runner == 'mac-ci-arm64-03-Gin' and os.getenv('AXIOM_RELEASE_MAC_ID') == '666'
                 and os.getenv('RUNNER_ENVIRONMENT') == 'self-hosted' and os.getenv('GITHUB_JOB') == 'native')
    if not (sys.platform == 'darwin' and (runner == 'mac-ci-arm64-02' or native_03)
            and os.getenv('GITHUB_REPOSITORY') == 'Mostorm-Labs/axiom'
            and os.getenv('GITHUB_EVENT_NAME') in ('push', 'workflow_dispatch')
            and os.getenv('GITHUB_ACTOR') == os.getenv('GITHUB_TRIGGERING_ACTOR') == 'luckievan'):
        return None
    # mac-tools.sh isolates HOME. Use the service account's actual private home.
    import pwd
    directory = Path(pwd.getpwuid(os.getuid()).pw_dir) / '.axiom-locked-assets-v1'
    directory.mkdir(mode=0o700, exist_ok=True)
    info = directory.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise RuntimeError('Unsafe locked asset cache')
    return directory


def matches(path, digest, size):
    if path.is_symlink() or not path.is_file() or path.stat().st_size != size:
        return False
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest() == digest


def stage_one(folder, tag, name, digest, cache):
    if Path(name).name != name or name in ('', '.', '..') or len(digest) != 64 or any(
            c not in '0123456789abcdef' for c in digest):
        raise ValueError('Invalid locked asset identity')
    asset, = [item for item in release_assets(tag) if item['name'] == name]
    size = asset['size']
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / name
    if matches(path, digest, size):
        return path
    seed = cache / digest if cache else None
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        candidate = Path(tmp) / 'asset'
        hit = seed and matches(seed, digest, size)
        if hit:
            shutil.copyfile(seed, candidate)
        else:
            transfer(API + 'assets/' + str(int(asset['id'])), candidate, size)
        if not matches(candidate, digest, size):
            raise ValueError('Locked asset SHA256 mismatch')
        candidate.chmod(0o600)
        if seed and not hit:
            with tempfile.TemporaryDirectory(dir=cache) as private:
                copy = Path(private) / 'asset'
                shutil.copy(candidate, copy)
                copy.replace(seed)
        candidate.replace(path)
    print('Verified locked asset', 'cache hit' if hit else 'download', flush=True)
    return path


def stage(semantic, skia):
    host = {'darwin':'macos-universal','win32':'windows-x64','linux':'linux-x86_64'}[sys.platform]
    sem = json.loads((REPO/'semantic-sdk.lock.json').read_text())
    gpu = json.loads((REPO/'r1-full-skia-sdk.lock.json').read_text())
    base = Path(os.environ['RUNNER_TEMP'])
    if sys.platform == 'win32' and os.getenv('GITHUB_JOB') == 'build-windows':
        import runpy
        directory = runpy.run_path(str(Path(__file__).with_name('windows_work_root.py')))['directory']
        base = directory()
    mirror = base / ('mirror-' + os.environ['GITHUB_RUN_ID'])
    cache = trusted_cache()
    tag = sem['releaseTag']
    index = stage_one(mirror / tag, tag, sem['indexAsset'], sem['indexSha256'], cache)
    locked = json.loads(index.read_bytes())
    if locked['releaseSetId'] != sem['releaseSetId']:
        raise ValueError('Semantic release set mismatch')
    for item in (locked['hostTools'][host], locked['runtimes'][semantic]):
        stage_one(mirror / tag, tag, item['asset'], item['sha256'], cache)
    if skia:
        item = gpu['targets'][skia]['variants']['release']
        stage_one(mirror / gpu['tag'], gpu['tag'], item['asset'], item['sha256'], cache)
    with open(os.environ['GITHUB_ENV'],'a',encoding='utf-8') as f:
        print(f'AXIOM_SDK_MIRROR={mirror}',file=f)
        print(f'CANVAS_SKIA_SDK_BASE_URL={mirror.as_uri()}',file=f)


if __name__ == '__main__':
    if sys.argv[1] == '--semantic-only':
        stage(sys.argv[2], None)
    elif sys.argv[1] == '--native':
        from build_native_sdk import TARGETS
        for target in sys.argv[2:]:
            stage(*TARGETS[target])
    elif len(sys.argv) == 2:
        from build_native_sdk import TARGETS
        stage(*TARGETS[sys.argv[1]])
    else:
        stage(*sys.argv[1:])
