"""Deliver only prevalidated same-run npm archives, with exact readback.

The workflow caller authenticates each candidate digest against its same-run
producer and supplies product-specific archive validators. This module never
constructs candidates or treats an unknown registry state as absence.
"""
import hashlib
from pathlib import Path
import re

from tools.release import parallel_policy, protocol_registry, registry_preflight, registry_readback


def deliver(*, identity, facts, candidates, include_mcp, validate, publish=None, readback=None, preflight=None):
    if not parallel_policy.ready('publish', identity, facts) or type(include_mcp) is not bool:
        raise ValueError('Unverified publication batch')
    expected = {registry_preflight.WEB, registry_preflight.PROTOCOL}
    if include_mcp:
        expected.add(registry_preflight.MCP)
    if not isinstance(candidates, dict) or set(candidates) != expected or not callable(validate):
        raise ValueError('Incomplete registry batch')
    prepared = {}
    for name in sorted(expected):
        try:
            item = candidates[name]
            path = Path(item['path'])
            version, digest = item['version'], item['sha256']
            if (set(item) != {'path', 'version', 'sha256'} or path.is_symlink() or not path.is_file()
                    or not isinstance(version, str) or not re.fullmatch(registry_readback.SEMVER, version)
                    or not isinstance(digest, str) or not re.fullmatch('[0-9a-f]{64}', digest)
                    or (name != registry_preflight.MCP and version != identity['version'])):
                raise ValueError('Invalid registry candidate')
            with path.open('rb') as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != digest:
                    raise ValueError('Registry candidate changed')
            validate(name, path, version, identity)
            prepared[name] = (path, version, protocol_registry.integrity(path))
        except (KeyError, TypeError, AttributeError, OSError) as error:
            raise ValueError('Malformed registry candidate') from error
    # Validate every candidate before the first external write. A retry reuses
    # the same authenticated files; existing different registry bytes fail.
    publish = publish or protocol_registry.publish_exact
    readback = readback or registry_readback.verify
    preflight = preflight or registry_preflight.check_auto
    states = preflight({name:version for name, (_, version, _) in prepared.items()})
    if (not isinstance(states, dict)
            or set(states) != {name + '@' + version for name, (_, version, _) in prepared.items()}
            or any(states[name + '@' + version] not in ('available', 'occupied') and not
                   (name in (registry_preflight.PROTOCOL, registry_preflight.MCP) and
                    states[name + '@' + version] == 'empty initialized')
                   for name, (_, version, _) in prepared.items())):
        raise ValueError('Registry state is unknown')
    for name, (_, version, integrity) in prepared.items():
        if states[name + '@' + version] == 'occupied':
            readback(name, version, integrity,
                     build=identity['build'] if name != registry_preflight.MCP else None)
    results = {}
    for name in (registry_preflight.WEB, registry_preflight.PROTOCOL, registry_preflight.MCP):
        if name not in prepared:
            continue
        path, version, integrity = prepared[name]
        if path.is_symlink() or not path.is_file() or protocol_registry.integrity(path) != integrity:
            raise ValueError('Registry candidate changed before publication')
        recovery_tag = f"axiom-recovery-{identity['run']}-{identity['attempt']}"
        options = dict(name=name, allow_first=False, recovery_tag=recovery_tag, allow_newer_latest=True)
        if states[name + '@' + version] == 'empty initialized':
            options['allow_empty'] = True
        result = publish(path, version, 'latest', **options)
        readback(name, version, integrity,
                 build=identity['build'] if name != registry_preflight.MCP else None)
        results[name] = result
    return results
