"""Stage only locked binary release assets for the existing Semantic/Skia resolvers.
The checkout token goes to api.github.com, never to a redirected download URL.
"""
import http.client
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


def stage(semantic, skia):
    host = {'darwin':'macos-universal','win32':'windows-x64','linux':'linux-x86_64'}[sys.platform]
    sem = json.loads((REPO/'semantic-sdk.lock.json').read_text())
    gpu = json.loads((REPO/'r1-full-skia-sdk.lock.json').read_text())
    mirror = Path(os.environ['RUNNER_TEMP'])/('mirror-'+os.environ['GITHUB_RUN_ID'])
    for tag, prefixes in [
        (sem['releaseTag'],[sem['indexAsset'],f'axiom-semantic-protoc-{host}-',f'axiom-semantic-runtime-{semantic}-']),
        *([(gpu['tag'],[gpu['targets'][skia]['variants']['release']['asset']])] if skia else []),
    ]:
        folder = mirror/tag
        folder.mkdir(parents=True,exist_ok=True)
        assets = transfer(API+'tags/'+tag)['assets']
        for prefix in prefixes:
            asset, = [x for x in assets if x['name'].startswith(prefix)]
            if Path(asset['name']).name != asset['name']:
                raise ValueError('Invalid release asset name')
            print(asset['name'],flush=True)
            # A single isolated job can resolve several targets using the same host tools.
            path = folder/asset['name']
            if not path.is_file() or path.stat().st_size != asset['size']:
                transfer(API+'assets/'+str(int(asset['id'])),path,asset['size'])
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
