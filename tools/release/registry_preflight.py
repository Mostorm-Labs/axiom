"""Read the exact release coordinates over TLS. Never consult npmrc or follow redirects."""
import http.client
import json
import os
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
WEB = '@mostorm/axiom'
PROTOCOL, MCP = WEB + '-protocol', WEB + '-mcp'
RN = WEB + '-react-native'
CONTROL = '2.3.0'


def coordinates(root=ROOT):
    def package(path):
        return json.loads((root / path / 'package.json').read_text(encoding='utf-8'))

    version = json.loads((root / 'sdk/version.json').read_text())['version']
    packages = {WEB: version, PROTOCOL: version}
    for suffix in ('', '-android', '-ios', '-macos', '-windows'):
        packages[RN + suffix] = version
    packages[MCP] = package('packages/axiom-mcp')['version']
    for name, expected in packages.items():
        folder = ('sdk/web' if name == WEB else 'sdk/protocol' if name == PROTOCOL
                  else 'packages/axiom-mcp' if name == MCP else 'sdk/react-native' + name[len(RN):])
        manifest = package(folder)
        # Protocol stamps the SDK version during pack, independently of its source template.
        if (manifest['name'] != name or not re.fullmatch(r'(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}', expected)
                or (name != PROTOCOL and manifest['version'] != expected)):
            raise ValueError('Inconsistent package identity')
    return packages


def get(path):
    token = os.environ.get('NODE_AUTH_TOKEN')
    if not token or not re.fullmatch(r'[!-~]+', token):
        raise ValueError('Missing registry identity')
    connection = http.client.HTTPSConnection('npm.nearhub.cc', timeout=15)
    try:
        connection.request('GET', path, headers={'Authorization': 'Bearer ' + token,
                                                 'Accept': 'application/json', 'Cache-Control': 'no-cache'})
        response = connection.getresponse()
        if response.status not in (200, 404):
            raise ValueError('Untrusted registry response')
        body = json.loads(response.read(16 * 1024 * 1024))
        if not isinstance(body, dict):
            raise ValueError('Unexpected registry metadata')
        return response.status, body
    finally:
        connection.close()


def inspect(name, version, first, read):
    path = '/' + name.replace('/', '%2f')
    status, package = read(path)
    code, exact = read(path + '/' + version)
    if status not in (200, 404):
        return 'unknown'
    if code == 200:
        return 'occupied' if (exact.get('name'), exact.get('version')) == (name, version) else 'unknown'
    if code != 404 or any(field in exact for field in ('version', 'versions', 'dist-tags')):
        return 'unknown'
    if status == 404:
        # A generic 404 may hide a private package. Only the trusted operator can
        # attest first creation for an exact coordinate on this reviewed SHA.
        if (first and not any(field in package for field in ('versions', 'dist-tags'))
                and package.get('error') == exact.get('error')
                and exact.get('error') in ('no such package', 'no such package available')):
            return 'first creation'
        return 'unknown'
    versions = package.get('versions')
    if package.get('name') != name or not isinstance(versions, dict) or not versions:
        return 'unknown'
    if name == WEB and CONTROL not in versions:
        return 'unknown'
    if version in versions or version in package.get('dist-tags', {}).values():
        return 'occupied'
    if first or exact.get('error') != 'version not found':
        return 'unknown'
    return 'available'


def check(packages, confirmed, read=get):
    entries = confirmed.split(',') if confirmed else []
    eligible = {name + '@' + packages[name] for name in (PROTOCOL, MCP)}
    if len(set(entries)) != len(entries) or not set(entries) <= eligible:
        raise ValueError('Invalid first publication scope')
    status, user = read('/-/whoami')
    if status != 200 or not isinstance(user.get('username'), str) or not user['username'].strip():
        raise ValueError('Authentication failed')
    status, sample = read('/@mostorm%2faxiom/' + CONTROL)
    if status != 200 or sample.get('name') != WEB or sample.get('version') != CONTROL:
        raise ValueError('Scope check failed')
    results = {}
    for name, version in packages.items():
        spec = name + '@' + version
        results[spec] = inspect(name, version, spec in entries, read)
    return results


def main():
    try:
        results = check(coordinates(), os.environ.get('FIRST_PUBLISH', ''))
    except Exception:
        print('Registry identity, scope, input or response could not be verified.', file=sys.stderr)
        return 1
    for spec, state in results.items():
        print(f'{spec} {state}')
    return int(any(state not in ('available', 'first creation') for state in results.values()))


if __name__ == '__main__':
    sys.exit(main())
