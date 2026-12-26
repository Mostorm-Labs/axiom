"""Keep local PR package identities in the job log without consuming artifact storage."""
import hashlib
import json
import os
from pathlib import Path
import sys
import zipfile


def record(platform):
    if platform == 'windows':
        folder = Path(os.environ['ROOT']) / ('packages' if os.environ['RUNNER_ENVIRONMENT'] == 'github-hosted' else 'packet/packages')
        target = 'windows'
    elif platform == 'web':
        folder = Path('out/preview-assets')
        target = 'js'
    else:
        raise ValueError(platform)
    sha = os.environ['GITHUB_SHA']
    build = int(os.environ['AXIOM_BUILD_NUMBER'])
    version = json.loads(Path('sdk/version.json').read_text())['version']
    lines = [f'### Verified {platform} {version}.{build} at `{sha}`', '']
    for name in [f'axiom-sdk-{target}.zip', f'axiom-demo-{platform}.zip']:
        path = folder / name
        with zipfile.ZipFile(path) as archive:
            manifest = json.loads(archive.read('manifest.json'))
            if (manifest['source_revision'], manifest['version'], manifest['buildNumber']) != (sha, version, build):
                raise ValueError(f'Unexpected identity for {name}')
        with path.open('rb') as data:
            digest = hashlib.file_digest(data, 'sha256').hexdigest()
        lines.append(f'- {name} SHA256 `{digest}`')
    print(*lines, sep='\n')
    with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as summary:
        print(*lines, sep='\n', file=summary)


if __name__ == '__main__':
    record(sys.argv[1])
