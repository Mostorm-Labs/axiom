#!/usr/bin/env python3
"""Check the installed local headless package against an expected identity."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('duplicate manifest key')
        result[key] = value
    return result


def verify(root, revision, sdk_version, platform='macos-arm64', adapter_revision=None):
    root = Path(root).resolve(strict=True)
    manifest = json.loads((root / 'HEADLESS-MANIFEST.json').read_text(), object_pairs_hook=unique)
    if (platform not in ('macos-arm64', 'windows-x64') or manifest.get('format') != 'axiom-headless-local-v1'
            or manifest.get('platform') != platform
            or manifest.get('windows_adapter_revision') != adapter_revision
            or (adapter_revision is not None and (platform != 'windows-x64'
                or not re.fullmatch('[0-9a-f]{40}', adapter_revision)))
            or manifest.get('qualification') != 'NOT_QUALIFIED' or manifest.get('dirty') is not False
            or manifest.get('source_revision') != revision or manifest.get('sdk_version') != sdk_version):
        raise ValueError('unexpected package identity')
    files = manifest.get('files')
    if not isinstance(files, dict) or not files:
        raise ValueError('invalid file inventory')
    for name, expected in files.items():
        path = PurePosixPath(name)
        if (not isinstance(name, str) or not name or path.is_absolute() or '..' in path.parts
                or '\\' in name or path.as_posix() != name or name == 'HEADLESS-MANIFEST.json'
                or not isinstance(expected, str) or not re.fullmatch('[0-9a-f]{64}', expected)):
            raise ValueError('invalid manifest entry')
    actual = set()
    for path in root.rglob('*'):
        if path.is_symlink() or (hasattr(path, 'is_junction') and path.is_junction()):
            raise ValueError('package contains a symbolic link')
        if path.is_file():
            name = path.relative_to(root).as_posix()
            if name != 'HEADLESS-MANIFEST.json':
                actual.add(name)
                if name not in files:
                    raise ValueError('unlisted file: ' + name)
                with path.open('rb') as stream:
                    if hashlib.file_digest(stream, 'sha256').hexdigest() != files[name]:
                        raise ValueError('file hash mismatch: ' + name)
        elif not path.is_dir():
            raise ValueError('unsupported package entry')
    if actual != set(files):
        raise ValueError('package files missing')
    return len(actual)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--sdk-version', required=True)
    parser.add_argument('--platform', choices=('macos-arm64', 'windows-x64'), default='macos-arm64')
    parser.add_argument('--adapter-revision', help='required for the adapted historical Windows drill only')
    args = parser.parse_args()
    if not re.fullmatch('[0-9a-f]{40}', args.revision) or not re.fullmatch(r'\d+\.\d+\.\d+\.\d+', args.sdk_version):
        parser.error('invalid expected identity')
    print('Verified %d package files' % verify(args.directory, args.revision, args.sdk_version,
                                              args.platform, args.adapter_revision))
