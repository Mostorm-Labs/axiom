#!/usr/bin/env python3
"""Seed a disposable npm consumer from the repository MCP dependency lock."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import tarfile


def metadata(archive):
    with tarfile.open(archive, 'r:gz') as tar:
        entries = [item for item in tar.getmembers() if item.name == 'package/package.json']
        if len(entries) != 1 or not entries[0].isfile() or entries[0].size > 1024 * 1024:
            raise ValueError('invalid package metadata')
        package = json.load(tar.extractfile(entries[0]))
        name = 'package/HEADLESS-MANIFEST.json' if package.get('name') == '@mostorm/axiom-headless-local' else 'package/manifest.json'
        manifests = [item for item in tar.getmembers() if item.name == name]
        manifest = None
        if manifests:
            if len(manifests) != 1 or not manifests[0].isfile() or manifests[0].size > 1024 * 1024:
                raise ValueError('invalid package manifest')
            manifest = json.load(tar.extractfile(manifests[0]))
        return package, manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lock', type=Path, required=True, help='matching source MCP package-lock.json')
    parser.add_argument('--output', type=Path, required=True, help='new consumer next to the packs directory')
    parser.add_argument('--tarball', type=Path, action='append', required=True)
    parser.add_argument('--revision', required=True, help='expected full source revision')
    parser.add_argument('--platform', choices=('macos-arm64', 'windows-x64'), default='macos-arm64')
    parser.add_argument('--adapter-revision', help='required for the adapted historical Windows drill only')
    args = parser.parse_args()
    if not re.fullmatch('[0-9a-f]{40}', args.revision):
        parser.error('revision must be a full lowercase SHA-1')
    output = args.output.absolute()
    if output.exists() or output.is_symlink():
        parser.error('output must be new')
    lock = json.loads(args.lock.read_text())
    if lock.get('lockfileVersion') != 3 or not isinstance(lock.get('packages'), dict):
        raise ValueError('unsupported source lock')
    source = lock['packages']['']
    packages = {name:entry for name,entry in lock['packages'].items()
                if name and not entry.get('dev') and not name.startswith('node_modules/@mostorm/')}
    dependencies = {}
    archives = {}
    for supplied in args.tarball:
        archive = supplied.resolve(strict=True)
        if archive.parent != (output.parent / 'packs').resolve(strict=True):
            raise ValueError('tarballs must be in the sibling packs directory')
        package, manifest = metadata(archive)
        name,version = package.get('name'),package.get('version')
        if name in archives or name not in ('@mostorm/axiom', '@mostorm/axiom-mcp', '@mostorm/axiom-headless-local'):
            raise ValueError('unexpected or duplicate local package')
        if not isinstance(version, str):
            raise ValueError('missing package version')
        if name in ('@mostorm/axiom','@mostorm/axiom-headless-local'):
            if not manifest or manifest.get('source_revision') != args.revision:
                raise ValueError('package revision differs from the expected source')
            if name == '@mostorm/axiom' and (manifest.get('kind') != 'js-sdk'
                    or manifest.get('sdk_version') != version + '.0' or package.get('buildNumber') != 0):
                raise ValueError('Web SDK identity differs from the local build')
            if name == '@mostorm/axiom-headless-local' and (manifest.get('format') != 'axiom-headless-local-v1'
                    or manifest.get('platform') != args.platform or manifest.get('dirty') is not False
                    or manifest.get('windows_adapter_revision') != args.adapter_revision
                    or manifest.get('qualification') != 'NOT_QUALIFIED'
                    or manifest.get('mcp_version') != source['version']
                    or manifest.get('sdk_version') != lock['packages']['node_modules/@mostorm/axiom']['version'] + '.0'):
                raise ValueError('host identity differs from the source lock')
        relative = 'file:../packs/' + archive.name
        raw = archive.read_bytes()
        item = {'version':version,'resolved':relative,
                'integrity':'sha512-'+base64.b64encode(hashlib.sha512(raw).digest()).decode('ascii')}
        for key in ('dependencies','engines'):
            if key in package:
                item[key] = package[key]
        if 'bin' in package:
            if not isinstance(package['bin'],dict):
                raise ValueError('unexpected package bin')
            item['bin'] = {key:value.removeprefix('./') for key,value in package['bin'].items()}
        packages['node_modules/'+name] = item
        dependencies[name] = relative
        archives[name] = package
    if set(archives) not in ({'@mostorm/axiom-headless-local'}, {'@mostorm/axiom','@mostorm/axiom-mcp'}):
        raise ValueError('provide the local host, or the matching SDK and MCP tarballs')
    relevant = ('@modelcontextprotocol/sdk','ws','zod')
    dependent = archives.get('@mostorm/axiom-headless-local') or archives['@mostorm/axiom-mcp']
    if any(dependent.get('dependencies',{}).get(name) != source['dependencies'].get(name) for name in relevant):
        raise ValueError('direct dependencies differ from the source lock')
    if '@mostorm/axiom-mcp' in archives:
        sdk = archives['@mostorm/axiom']
        if (archives['@mostorm/axiom-mcp']['version'] != source['version']
                or sdk['version'] != lock['packages']['node_modules/@mostorm/axiom']['version']
                or dependent['dependencies'].get('@mostorm/axiom') != source['dependencies']['@mostorm/axiom']):
            raise ValueError('SDK or MCP identity differs from the source lock')
    package = {'name':'axiom-w14-consumer','version':'1.0.0','private':True,'dependencies':dependencies}
    packages[''] = {'name':package['name'],'version':package['version'],'dependencies':dependencies}
    result = {'name':package['name'],'version':package['version'],'lockfileVersion':3,'requires':True,'packages':packages}
    output.mkdir(parents=True)
    (output/'package.json').write_text(json.dumps(package,indent=2)+'\n')
    (output/'package-lock.json').write_text(json.dumps(result,indent=2)+'\n')
    print('Seeded %d locked dependency entries' % (len(packages)-1))


if __name__ == '__main__':
    main()
