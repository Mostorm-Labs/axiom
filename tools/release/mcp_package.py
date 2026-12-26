"""Pack the tested MCP dist and publish only the restored, verified archive."""
import json
import os
from pathlib import Path
import re
import subprocess
import tarfile

from tools.release.protocol_registry import publish_exact
from tools.release.version_identity import SEMVER

NAME = '@mostorm/axiom-mcp'
ARCHIVE = 'axiom-mcp.tgz'
REQUIRED = {'dist/server.js', 'dist/index.js', 'dist/index.d.ts', 'dist/files.py',
            'dist/windows_files.py', 'README.md'}


def verify(path, expected, tested=None):
    if (expected['name'] != NAME or not re.fullmatch(SEMVER, expected['version'])
            or expected.get('private') or expected.get('publishConfig')
            or not re.fullmatch(r'\^' + SEMVER, expected['dependencies']['@mostorm/axiom'])):
        raise ValueError('Unexpected MCP identity or SDK dependency')
    with tarfile.open(path, 'r:gz') as tar:
        members = tar.getmembers()
        files = set()
        for item in members:
            name = item.name.removeprefix('package/')
            if (not item.isfile() or name == item.name or name in files or
                    (name not in {'package.json', 'README.md'} and
                     not re.fullmatch(r'dist/[\w-]+(?:\.js|\.d\.ts|\.py)', name))):
                raise ValueError('Unexpected MCP package member')
            files.add(name)
        if tested is not None:
            built = {p.relative_to(tested).as_posix() for p in (tested/'dist').rglob('*') if p.is_file()}
            if files != built | {'package.json', 'README.md'}:
                raise ValueError('Missing or extra MCP distribution files')
            for name in built | {'README.md'}:
                if tar.extractfile('package/' + name).read() != (tested/name).read_bytes():
                    raise ValueError('MCP tarball differs from tested content')
        if not REQUIRED <= files or json.load(tar.extractfile('package/package.json')) != expected:
            raise ValueError('Incomplete or mismatched MCP package')


def metadata(source):
    package = json.loads((source / 'package.json').read_text())
    for key in ('devDependencies', 'scripts'):
        package.pop(key, None)
    return package


def pack(source, tested, output, env):
    package = metadata(source)
    (tested / 'package.json').write_text(json.dumps(package, indent=2) + '\n')
    output.mkdir(parents=True, exist_ok=True)
    npm = 'npm.cmd' if os.name == 'nt' else 'npm'
    subprocess.run([npm, 'pack', '--ignore-scripts', '--pack-destination', output.resolve()],
                   cwd=tested, check=True, env=env)
    path = output / f"mostorm-axiom-mcp-{package['version']}.tgz"
    verify(path, package, tested)
    path.rename(output / ARCHIVE)


if __name__ == '__main__':
    package = metadata(Path('packages/axiom-mcp'))
    archive = Path('release-assets') / ARCHIVE
    verify(archive, package)
    print(publish_exact(archive.resolve(), package['version'], 'latest', name=NAME))
