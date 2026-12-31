"""Derive private registry archives from verified same-attempt release packets."""
import hashlib
import os
from pathlib import Path

from tools.release import (exchange, mcp_package, npm_publish, protocol_package, protocol_packet,
                           registry_preflight, web_first)


def digest(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError('Missing verified registry source')
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def prepare(*, identity, facts, delivery, payload, directory, api):
    """Restore Protocol and prepare Web, without receiving publication tokens."""
    root, delivery, workspace = Path(directory), Path(delivery), Path.cwd()
    if root.exists() or root.is_symlink() or not root.parent.is_dir():
        raise ValueError('Invalid registry staging directory')
    root.mkdir(mode=0o700)
    files = payload['files']
    coordinates = registry_preflight.coordinates(workspace)
    if (coordinates.get(registry_preflight.WEB) != identity['version']
            or coordinates.get(registry_preflight.PROTOCOL) != identity['version']
            or (registry_preflight.MCP in coordinates) != ('axiom-mcp.tgz' in files)):
        raise ValueError('Registry candidates differ from admitted release scope')
    web = delivery/'axiom-sdk-js.zip'
    if digest(web) != files['axiom-sdk-js.zip']:
        raise ValueError('Web source does not match verified delivery')
    source = root/'source'
    web_identity = npm_publish.prepare_package(web, source, identity['sha'])
    if web_identity['version'] != identity['version'] or web_identity['buildNumber'] != identity['build']:
        raise ValueError('Web source identity differs from release')
    if '-rc.' in identity.get('ref',''):
        from tools.release import candidate_npm
        web_tar = candidate_npm.full_archive(identity,root,api)
    else:
        web_first.command(root, 'npm', 'pack', './source', '--offline', '--ignore-scripts')
        web_tar = root/f"mostorm-axiom-{identity['version']}.tgz"
    web_first.consume(root/'consumer', web_tar, source, {'version':identity['version'], 'build':str(identity['build'])})
    protocol_files, packet = protocol_packet.collect(identity, facts, api=api)
    protocol_dir = root/'protocol'
    protocol_dir.mkdir(mode=0o700)
    exchange.restore({'protocol':(protocol_files, packet)}, protocol_dir)
    protocol_tar = protocol_dir/'candidate.tgz'
    if digest(protocol_tar) != protocol_files['candidate.tgz']:
        raise ValueError('Protocol packet changed')
    isolated = {key:os.environ.pop(key, None) for key in ('GH_TOKEN', 'AXIOM_SEALED_IDENTITY', 'WECOM_ROBOTS_KEY')}
    try:
        version, tag = protocol_package.validate_archive(protocol_tar, str(identity['run']), identity['build'],
                                                           identity['version'], workspace)
    finally:
        for key, value in isolated.items():
            if value is not None:
                os.environ[key] = value
    if version != identity['version'] or tag != 'latest':
        raise ValueError('Protocol package identity differs from release')
    result = {
        registry_preflight.WEB: {'path':web_tar, 'version':identity['version'], 'sha256':digest(web_tar)},
        registry_preflight.PROTOCOL: {'path':protocol_tar, 'version':version, 'sha256':digest(protocol_tar)},
    }
    if 'axiom-mcp.tgz' in files:
        archive = delivery/'axiom-mcp.tgz'
        if digest(archive) != files['axiom-mcp.tgz']:
            raise ValueError('MCP packet changed')
        package = mcp_package.metadata(workspace/'packages/axiom-mcp')
        mcp_package.verify(archive, package)
        if coordinates.get(registry_preflight.MCP) != package['version']:
            raise ValueError('MCP package is outside admitted release scope')
        result[registry_preflight.MCP] = {'path':archive, 'version':package['version'], 'sha256':digest(archive)}
    return result
