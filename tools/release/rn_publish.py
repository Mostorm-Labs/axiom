"""Publish only selected, sealed RN archives. No retry of an uncertain write."""
import json
import os
from pathlib import Path
import sys

from tools.release import exchange, local_delivery as delivery, registry_preflight as registry
from tools.release.protocol_registry import integrity, npm


def state(name, version, build, expected):
    responses = {}

    def read(path):
        responses[path] = registry.get(path)
        return responses[path]

    status = registry.inspect(name, version, False, read)
    if status == 'available':
        return status
    path = '/' + name.replace('/', '%2f')
    code, package = responses[path]
    exact, entry = responses[path + '/' + version]
    if (status == 'occupied' and code == exact == 200 and package.get('name') == name and
            package.get('dist-tags', {}).get('latest') == version and
            all(item.get('name') == name and item.get('version') == version and
                item.get('buildNumber') == build and item.get('dist', {}).get('integrity') == expected
                for item in (entry, package['versions'][version]))):
        return 'identical'
    raise ValueError('Unknown or conflicting RN coordinate')


def publish(root, files):
    build = delivery.read_identity(delivery.REPO)
    version = build['version']
    names = {file: name for role in delivery.RN for file, name in delivery.rn_names(role, build).items()}
    if (len(names) != 5 or os.environ['GITHUB_JOB'] != 'publish-rn-npm' or
            os.environ['RUNNER_ENVIRONMENT'] != 'github-hosted' or
            os.environ['GITHUB_REF'] != 'refs/tags/v' + version or
            os.environ['GITHUB_RUN_NUMBER'] != str(build['buildNumber'])):
        raise ValueError('Wrong RN delivery scope')
    pending = []
    for file, name in names.items():
        archive = root / file
        if archive.is_symlink() or not archive.is_file():
            raise ValueError('Expected a local RN archive')
        # A relative owner/name.tgz is parsed by npm as a hosted Git repository.
        archive = archive.resolve(strict=True)
        exchange.binding('winrn' if name.endswith('-windows') else 'apple', {file: files[file]})
        if exchange.digest(archive) != files[file]:
            raise ValueError('Changed RN archive')
        delivery.check_tarball(archive, name, os.environ['GITHUB_SHA'], build)
        expected = integrity(archive)
        if state(name, version, build['buildNumber'], expected) == 'available':
            pending.append((archive, name, expected))
    # Validate the entire batch before writing any member. A race or a transport
    # failure can only be reconciled by exact, authenticated registry readback.
    for archive, name, expected in pending:
        if state(name, version, build['buildNumber'], expected) == 'identical':
            continue
        result = npm('publish', str(archive), '--ignore-scripts', '--access=restricted', '--tag=latest')
        verified = state(name, version, build['buildNumber'], expected)
        if result.returncode or verified != 'identical':
            raise ValueError('RN publication could not be confirmed')
    print('Verified five selected private RN packages and latest tags.')


if __name__ == '__main__':
    try:
        publish(Path('release-assets'), json.loads(os.environ['DELIVERY_FILES'])['files'])
    except Exception:
        sys.exit('RN verification failed. Check registry state before recovery.')
