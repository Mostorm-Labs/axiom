#!/usr/bin/env python3
"""Stage the unpackaged, bundled Axiom RNW Demo for axfoundation deployment."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import stat
import struct
import tempfile


ENTRY = 'AxiomRNPhysical.exe'
MANIFEST = 'runtime-manifest.json'
BUILD_INFO = 'axiom-build.json'
PE_PAYLOADS = (ENTRY, 'axiom.dll', 'MostormAxiom.dll')
REQUIRED = {
    *PE_PAYLOADS, 'Microsoft.ReactNative.dll', 'hermes.dll',
    'Bundle/index.windows.bundle', 'icudtl.dat', 'AxiomAssets/icudtl.dat',
}
SCRIPTS = ('test_rnw_health.ps1', 'test_rnw_switch.ps1')


def regular_files(root):
    """Validate every path before traversing or copying it, including junctions."""
    info = root.lstat()
    if root.is_symlink() or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f'Linked output is ineligible for packaging: {root}')
    if stat.S_ISDIR(info.st_mode):
        for child in sorted(root.iterdir()):
            yield from regular_files(child)
    elif stat.S_ISREG(info.st_mode):
        yield root
    else:
        raise ValueError(f'Not a regular file or directory: {root}')


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def file_records(root, files):
    return [{'path': file.relative_to(root).as_posix(), 'bytes': file.stat().st_size, 'sha256': sha256(file)}
            for file in files]


def require_x64(path):
    with path.open('rb') as stream:
        if stream.read(2) != b'MZ':
            raise ValueError(f'Missing PE header in {path}')
        stream.seek(0x3c)
        offset = stream.read(4)
        if len(offset) == 4:
            stream.seek(struct.unpack('<I', offset)[0])
            if stream.read(6) == b'PE\0\0\x64\x86':
                return
    raise ValueError(f'Expected an x64 Windows binary: {path}')


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')


def make_package(source, native, destination, version, revision):
    if not re.fullmatch(r'[a-zA-Z0-9][a-zA-Z0-9._-]{0,79}', version) or version.endswith('.'):
        raise ValueError('Use a version made of letters, digits, dashes, dots or underscores')
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('Use the full checkout SHA')
    if destination.exists() or destination.is_symlink():
        raise ValueError(f'Version already staged: {destination}')
    native_info = json.loads((native / 'native-manifest.json').read_text(encoding='utf-8'))
    if (native_info['target'] != 'windows-x64' or native_info['source_revision'] != revision or
            native_info['dirty']):
        raise ValueError('A deployment package requires a clean, matching Windows x64 native install')

    files = {file.relative_to(source).as_posix(): file for file in regular_files(source)
             if file.suffix.lower() not in {'.pdb', '.ipdb', '.iobj', '.ilk', '.exp', '.lib'}}
    missing = {name for name in REQUIRED if name not in files or not files[name].stat().st_size}
    if missing:
        raise ValueError(f'Incomplete bundled Release build, missing: {", ".join(sorted(missing))}')
    for name in PE_PAYLOADS:
        require_x64(files[name])
    expected = native_info['files']
    for name, entry in (('axiom.dll', 'bin/axiom.dll'), ('icudtl.dat', 'assets/icudtl.dat'),
                        ('AxiomAssets/icudtl.dat', 'assets/icudtl.dat')):
        if sha256(files[name]) != expected[entry]:
            raise ValueError(f'{name} does not match the native install for {revision}')

    for script in SCRIPTS:
        files[script] = Path(__file__).with_name(script)
    for license_file in regular_files(native / 'licenses'):
        path = 'AxiomLicenses/' + license_file.relative_to(native / 'licenses').as_posix()
        files[path] = license_file
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.rnw-package-', dir=destination.parent) as temp:
        staging = Path(temp) / 'payload'
        for relative, source_file in files.items():
            target = staging / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source_file, target)
        write_json(staging / BUILD_INFO, {'revision': revision, 'target': 'windows-x64',
                                         'configuration': 'Release', 'sdkVersion': native_info['sdk_version']})
        manifest = {'schemaVersion': 1, 'project': 'axiom', 'version': version, 'entrypoint': ENTRY,
                    'healthCheck': SCRIPTS[0], 'guardCheck': SCRIPTS[1],
                    'files': file_records(staging, regular_files(staging))}
        write_json(staging / MANIFEST, manifest)
        staging.rename(destination)
    return {'packagePath': str(destination), 'version': version, 'revision': revision,
            'manifestSha256': sha256(destination / MANIFEST)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--native-install', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--version', required=True)
    parser.add_argument('--revision', required=True)
    args = parser.parse_args()
    print(json.dumps(make_package(args.source, args.native_install, args.output, args.version, args.revision)))


if __name__ == '__main__':
    main()
