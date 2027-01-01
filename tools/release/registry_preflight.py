"""Read the exact release coordinates over TLS. Never consult npmrc or follow redirects."""
import http.client
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
WEB = '@mostorm/axiom'
PROTOCOL, MCP = WEB + '-protocol', WEB + '-mcp'
CONTROL = '2.3.0'
SOURCE_FILES = ('sdk/version.json', 'sdk/release-plan.json', 'sdk/web/package.json',
                'sdk/protocol/package.json', 'packages/axiom-mcp/package.json')


def latest_at_least(latest, target):
    pattern = r'(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}'
    if not isinstance(latest, str) or not isinstance(target, str) or not re.fullmatch(pattern, latest) or not re.fullmatch(pattern, target):
        return False
    return tuple(map(int, latest.split('.'))) >= tuple(map(int, target.split('.')))


def release_plan(root=ROOT):
    """An opt-in and a signing exception expire independently at the next version."""
    version = json.loads((root / 'sdk/version.json').read_text())['version']
    plan = json.loads((root / 'sdk/release-plan.json').read_text())
    if not isinstance(plan, dict) or set(plan) - {'unsignedWindows', 'mcp'} or any(
            not isinstance(v, str) or not re.fullmatch(r'(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}', v)
            for v in plan.values()):
        raise ValueError('Invalid SDK release scope')
    selected = {k for k, v in plan.items() if v == version}
    return selected


def first_coordinates(packages):
    return {name + '@' + packages[name] for name in (PROTOCOL, MCP) if name in packages}


def coordinates(root=ROOT):
    def package(path):
        return json.loads((root / path / 'package.json').read_text(encoding='utf-8'))

    version = json.loads((root / 'sdk/version.json').read_text())['version']
    packages = {WEB: version, PROTOCOL: version}
    selected = release_plan(root)
    if 'mcp' in selected:
        packages[MCP] = package('packages/axiom-mcp')['version']
    for name, expected in packages.items():
        folder = ('sdk/web' if name == WEB else 'sdk/protocol' if name == PROTOCOL
                  else 'packages/axiom-mcp')
        manifest = package(folder)
        if name != MCP and manifest.get('publishConfig') != {
                'registry': 'https://npm.nearhub.cc/', 'access': 'restricted', 'tag': 'latest'}:
            raise ValueError('Unexpected registry policy')
        # Protocol stamps the SDK version during pack, independently of its source template.
        if (manifest['name'] != name or not re.fullmatch(r'(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}', expected)
                or (name != PROTOCOL and manifest['version'] != expected)):
            raise ValueError('Inconsistent package identity')
    return packages


def coordinates_at(revision, *, repository=ROOT):
    """Read release coordinates from the exact commit, independently of main."""
    if not isinstance(revision, str) or not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('Invalid release source revision')
    env = os.environ | {'GIT_NO_REPLACE_OBJECTS': '1'}
    try:
        raw = subprocess.check_output(['git', 'ls-tree', '-r', '-z', revision, '--', *SOURCE_FILES],
                                      cwd=repository, env=env)
        entries = {}
        for item in raw.split(b'\0'):
            if not item:
                continue
            header, name = item.split(b'\t', 1)
            mode, kind, blob = header.split(b' ')
            path = name.decode('utf-8')
            if (mode != b'100644' or kind != b'blob' or path not in SOURCE_FILES or path in entries
                    or not re.fullmatch(b'[0-9a-f]{40}', blob)):
                raise ValueError('Invalid release source file')
            entries[path] = blob.decode('ascii')
        if set(entries) != set(SOURCE_FILES):
            raise ValueError('Incomplete release source')
        with tempfile.TemporaryDirectory(prefix='axiom-release-source-') as directory:
            root = Path(directory)
            for path, blob in entries.items():
                size = subprocess.check_output(['git', 'cat-file', '-s', blob], cwd=repository, env=env)
                if not re.fullmatch(b'[1-9][0-9]*\n', size) or int(size) > 1024 * 1024:
                    raise ValueError('Invalid release source size')
                data = subprocess.check_output(['git', 'cat-file', 'blob', blob], cwd=repository, env=env)
                if len(data) != int(size):
                    raise ValueError('Incomplete release source file')
                target = root / path
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
            return coordinates(root)
    except (OSError, subprocess.CalledProcessError, UnicodeError) as error:
        raise ValueError('Cannot read release source') from error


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


def inspect(name, version, first, read, *, legacy_control=True, reserved_empty=False, newest=False):
    path = '/' + name.replace('/', '%2f')
    status, package = read(path)
    code, exact = read(path + '/' + version)
    if status not in (200, 404) or (status == 200 and 'error' in package):
        return 'unknown'
    if code == 200:
        return 'occupied' if (exact.get('name'), exact.get('version')) == (name, version) else 'unknown'
    if code != 404 or set(exact) != {'error'}:
        return 'unknown'
    if status == 404:
        # A generic 404 may hide a private package. Only the trusted operator can
        # attest first creation for an exact coordinate on this reviewed SHA.
        if (first and package == exact
                and exact.get('error') in ('no such package', 'no such package available')):
            return 'first creation'
        return 'unknown'
    versions = package.get('versions')
    if (package.get('name') != name or not isinstance(versions, dict)
            or (not versions and (legacy_control or not reserved_empty or name not in (PROTOCOL, MCP)))):
        return 'unknown'
    if legacy_control and name == WEB and CONTROL not in versions:
        return 'unknown'
    tags = package.get('dist-tags', {})
    if not isinstance(tags, dict) or (not versions and ('dist-tags' not in package or tags)):
        return 'unknown'
    if version in versions or version in tags.values():
        return 'occupied'
    if newest and versions and (tags.get('latest') not in versions or not latest_at_least(version, tags['latest'])
                                or any(latest_at_least(v, version) for v in versions)):
        return 'superseded or unknown'
    if first or exact['error'] != f"this version doesn't exist: {version}":
        return 'unknown'
    return 'empty initialized' if not versions else 'available'


def check(packages, confirmed, read=get):
    entries = confirmed.split(',') if confirmed else []
    eligible = first_coordinates(packages)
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


def reserved_namespaces(value):
    """An administrator may attest pre-created, empty, access-controlled namespaces."""
    if not isinstance(value, str): raise ValueError('Invalid initialized namespace configuration')
    names = value.split(',') if value else []
    if len(names) != len(set(names)) or not set(names) <= {PROTOCOL, MCP}:
        raise ValueError('Invalid initialized namespace configuration')
    return set(names)


def verify_namespaces(api, environment, value):
    """Require nonempty attestations to come from this protected environment."""
    names = reserved_namespaces(value)
    if not names:
        return names
    if environment not in ('axiom-release-preflight', 'axiom-release-publish'):
        raise ValueError('Unexpected namespace attestation environment')
    record = api('environments/'+environment+'/variables/AXIOM_EMPTY_NAMESPACES')
    if not isinstance(record, dict) or record.get('name') != 'AXIOM_EMPTY_NAMESPACES' or record.get('value') != value:
        raise ValueError('Namespace attestation is not environment-scoped')
    return names


def check_auto(packages, confirmed='', read=get, *, namespaces=None, newest=False):
    """Verify registry visibility without a per-version operator assertion.

    A 404 alone never proves absence or permission. An administrator may
    attest an initialized empty namespace only when current authenticated
    metadata explicitly identifies it and shows no versions or tags.
    """
    if confirmed:
        raise ValueError('Automatic admission cannot attest first creation')
    reserved = reserved_namespaces(os.environ.get('AXIOM_EMPTY_NAMESPACES', '') if namespaces is None else namespaces)
    status, user = read('/-/whoami')
    if status != 200 or not isinstance(user.get('username'), str) or not user['username'].strip():
        raise ValueError('Authentication failed')
    path = '/' + WEB.replace('/', '%2f')
    status, package = read(path)
    versions = package.get('versions')
    if status != 200 or package.get('name') != WEB or not isinstance(versions, dict) or not versions:
        raise ValueError('Scope check failed')
    candidates = sorted(version for version in versions if isinstance(version, str)
                        and re.fullmatch(r'(?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2}', version))
    if not candidates:
        raise ValueError('Scope check failed')
    sample = candidates[-1]
    status, exact = read(path + '/' + sample)
    if status != 200 or exact.get('name') != WEB or exact.get('version') != sample:
        raise ValueError('Scope check failed')
    return {name + '@' + version: inspect(name, version, False, read, legacy_control=False,
                                        reserved_empty=name in reserved, newest=newest)
            for name, version in packages.items()}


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
