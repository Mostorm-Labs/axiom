#!/usr/bin/env python3
"""Stage candidate-only POSIX probes with a caller-supplied trusted revision.

The historical probes remain unchanged. The operator must obtain the expected
revision independently, never from the SDK or host under examination.
"""
import argparse
import hashlib
import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
HISTORICAL = '099372fee96a421a025acc50fbe95712770a3edb'
SOURCES = {
    'native-client.py': '0e1b5a03e319404f6afa72f75f4d1ceaa911ea6f6204695f81f3792e10c314b2',
    'verify-fresh-input.mjs': 'bbf6a0cdba70874f5f6c93fa448fa26d5fd1b5eac299cb491c4729dc5ca44686',
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--expected-revision', required=True,
                        help='independently trusted full lowercase candidate commit SHA')
    parser.add_argument('--output', required=True, type=Path,
                        help='new private directory below this worktree out/')
    args = parser.parse_args()
    revision = args.expected_revision
    if not re.fullmatch(r'[0-9a-f]{40}', revision) or revision == HISTORICAL:
        parser.error('expected candidate must be a distinct full lowercase commit SHA')
    output = args.output.absolute()
    allowed = (ROOT / 'out').resolve(strict=True)
    parent = output.parent.resolve(strict=True)
    if not parent.is_relative_to(allowed) or output.exists() or output.is_symlink():
        parser.error('output must be new, with an existing parent below this worktree out/')

    scripts = {}
    for name, expected in SOURCES.items():
        source = ROOT / 'verification/w14-install' / name
        data = source.read_bytes()
        if digest(data) != expected:
            raise ValueError('original probe changed: ' + name)
        scripts[name] = data.decode('utf-8')

    replacements = {
        'native-client.py': (f"edit(runtime, source, '{HISTORICAL}')", f"edit(runtime, source, '{revision}')"),
        'verify-fresh-input.mjs': (f"windows?windowsRevision:'{HISTORICAL}'", f"windows?windowsRevision:'{revision}'"),
    }
    for name, (before, after) in replacements.items():
        if scripts[name].count(before) != 1:
            raise ValueError('probe identity anchor changed: ' + name)
        scripts[name] = scripts[name].replace(before, after, 1)

    output.mkdir(mode=0o700)
    generated = {}
    for name, content in scripts.items():
        data = content.encode('utf-8')
        with (output / name).open('xb') as stream:
            stream.write(data)
        generated[name] = digest(data)
    manifest = {'format': 'axiom-w14-posix-probes-v1',
                'expected_source_revision': revision,
                'expected_revision_authority': 'explicit operator input',
                'original_sha256': SOURCES, 'generated_sha256': generated}
    with (output / 'probe-manifest.json').open('x', encoding='utf-8') as stream:
        json.dump(manifest, stream, indent=2)
        stream.write('\n')
    print(json.dumps(manifest, indent=2))


if __name__ == '__main__':
    main()
