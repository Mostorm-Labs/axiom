"""Independently read the exact private registry tarball and verify its bytes."""
import base64
import hashlib
import http.client
import os
import re

from tools.release import registry_preflight

LIMIT = 2 * 1024**3
PACKAGES = {registry_preflight.WEB, registry_preflight.PROTOCOL, registry_preflight.MCP}
SEMVER = r'(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)'


def verify(name, version, expected_integrity, *, build=None, read=registry_preflight.get,
           connection=http.client.HTTPSConnection):
    if (name not in PACKAGES or not isinstance(version, str) or not re.fullmatch(SEMVER, version)
            or not isinstance(expected_integrity, str)
            or not re.fullmatch(r'sha512-[A-Za-z0-9+/]{86}==', expected_integrity)
            or (build is not None and (type(build) is not int or build < 1))):
        raise ValueError('Invalid registry readback identity')
    token = os.environ.get('NODE_AUTH_TOKEN', '')
    if not re.fullmatch(r'[!-~]+', token):
        raise ValueError('Missing registry identity')
    path = '/' + name.replace('/', '%2f')
    status, package = read(path)
    code, item = read(path + '/' + version)
    tar_path = '/' + name + '/-/' + name.split('/')[-1] + '-' + version + '.tgz'
    versions = package.get('versions', {})
    latest = package.get('dist-tags', {}).get('latest')
    parent_item = versions.get(version) if isinstance(versions, dict) else None
    if (status != 200 or code != 200 or package.get('name') != name
            or not isinstance(versions, dict) or not registry_preflight.latest_at_least(latest, version) or latest not in versions
            or not isinstance(parent_item, dict) or not isinstance(item, dict)
            or any(entry.get('name') != name or entry.get('version') != version
                   or (build is not None and entry.get('buildNumber') != build)
                   or entry.get('dist', {}).get('integrity') != expected_integrity
                   or entry.get('dist', {}).get('tarball') != 'https://npm.nearhub.cc' + tar_path
                   for entry in (parent_item, item))):
        raise ValueError('Registry metadata does not match verified batch')
    client = connection('npm.nearhub.cc', timeout=90)
    try:
        client.request('GET', tar_path, headers={'Authorization': 'Bearer ' + token, 'Cache-Control': 'no-cache'})
        response = client.getresponse()
        if response.status != 200:
            raise ValueError('Registry tarball unavailable or redirected')
        digest, size = hashlib.sha512(), 0
        while chunk := response.read(1024 * 1024):
            size += len(chunk)
            if size > LIMIT:
                raise ValueError('Registry tarball too large')
            digest.update(chunk)
        actual = 'sha512-' + base64.b64encode(digest.digest()).decode('ascii')
        if not size or actual != expected_integrity:
            raise ValueError('Registry tarball differs from verified batch')
    finally:
        client.close()
