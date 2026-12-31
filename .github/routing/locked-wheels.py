"""Cache only verified platform wheels in Axiom's own runner directory."""
from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
import time
from urllib.request import Request, urlopen


def download(url, start, end):
    for attempt in range(5):
        try:
            with urlopen(Request(url, headers={'Range': f'bytes={start}-{end}'}), timeout=45) as response:
                span = response.headers.get('Content-Range', '')
                if response.status != 206 or not re.fullmatch(fr'bytes {start}-{end}/[0-9]+', span):
                    raise OSError('Wrong wheel range')
                data = response.read(end - start + 2)
                if len(data) != end - start + 1:
                    raise OSError('Short wheel response')
                return data
        except OSError:
            if attempt == 4:
                raise
            time.sleep(2 ** attempt)


def resolve(cache, url, digest, size):
    wheel = cache / url.rsplit('/', 1)[1]
    if wheel.is_symlink():
        raise ValueError('Unexpected wheel symlink')
    if wheel.is_file() and sha256(wheel.read_bytes()).hexdigest() == digest:
        return wheel
    if not 0 < size < 64 * 1024 ** 2:
        raise ValueError('Unexpected wheel size')
    chunk = 1024 ** 2
    with TemporaryDirectory(dir=cache) as temp, ThreadPoolExecutor(max_workers=6) as pool:
        parts = [pool.submit(download, url, i, min(i + chunk, size) - 1) for i in range(0, size, chunk)]
        staging = Path(temp) / wheel.name
        with staging.open('wb') as output:
            for part in parts:
                output.write(part.result())
        if sha256(staging.read_bytes()).hexdigest() != digest:
            raise ValueError('Wheel digest mismatch')
        staging.replace(wheel)
    return wheel


def cache_directory(platform):
    if sys.platform == 'win32' and os.getenv('GITHUB_JOB') == 'build-windows':
        import runpy
        directory = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'tools/release/windows_work_root.py'))['directory']
        return directory() / f'axiom-{platform}-wheels'
    return Path(os.environ['RUNNER_TEMP']).parent / f'axiom-{platform}-wheels'


if __name__ == '__main__':
    platform = {'darwin': 'mac', 'win32': 'windows', 'linux': 'linux'}[sys.platform]
    cache = cache_directory(platform)
    cache.mkdir(mode=0o700, exist_ok=True)
    if cache.is_symlink() or (sys.platform == 'win32' and cache.is_junction()):
        raise ValueError('Unexpected wheel cache symlink')
    requirements = Path(sys.prefix) / "axiom-locked-wheels.txt"
    with requirements.open('w') as output:
        for spec in Path(__file__).with_name(f'{platform}-wheels.txt').read_text().splitlines():
            size, spec = spec.split()
            url, digest = spec.split('#sha256=')
            wheel = resolve(cache, url, digest, int(size))
            print(f'{wheel.as_uri()} --hash=sha256:{digest}', file=output)
    subprocess.run([sys.executable, '-m', 'pip', '--isolated', '--disable-pip-version-check',
                    'install', '--no-index', '--require-hashes', '--no-cache-dir', '--no-deps',
                    '-r', requirements], check=True)
