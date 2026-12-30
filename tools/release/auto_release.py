"""Publish the authenticated same-run batch to registries and GitHub in order."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil

from tools.release import (auto_github, auto_registry, batch_manifest, draft_start, package_inventory,
                           parallel_policy, recovery_state, registry_candidates, registry_preflight, trusted_run)


def deliver(*, identity, facts, payload, directory, api, artifact_bytes, asset_bytes, restore,
            create, transport, prepare=registry_candidates.prepare, registry=auto_registry.deliver,
            github_publish=auto_github.publish, authenticate=recovery_state.authenticate_manifest):
    if not parallel_policy.ready('publish', identity, facts):
        raise ValueError('Unverified release batch')
    files = payload['files']
    public = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
    if (not isinstance(files, dict) or not public <= set(files) or set(files) - public - {'axiom-mcp.tgz'}
            or any(not isinstance(value, str) or not re.fullmatch('[0-9a-f]{64}', value) for value in files.values())):
        raise ValueError('Invalid verified delivery scope')
    root = Path(directory)
    if not root.is_dir() or root.is_symlink():
        raise ValueError('Invalid automatic release staging')
    delivery = root/'delivery'
    # Npm credentials are not available while the packet and candidates are prepared.
    npm_token = os.environ.pop('NODE_AUTH_TOKEN', None)
    if not npm_token:
        raise ValueError('Missing private registry identity')
    try:
        restore(payload, delivery)
        if not delivery.is_dir() or delivery.is_symlink() or {p.name for p in delivery.iterdir()} != set(files):
            raise ValueError('Unexpected restored delivery')
        for name, expected in files.items():
            path = delivery/name
            if path.is_symlink() or not path.is_file():
                raise ValueError('Missing delivery file')
            with path.open('rb') as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != expected:
                    raise ValueError('Delivery file changed')
        digests = {name:files[name] for name in public}
        manifest = batch_manifest.contents(identity, digests, public)
        authenticate(identity, digests, public, api, artifact_bytes, manifest)
        draft_start.preflight(identity=identity, facts=facts, digests=digests, expected=public,
                              api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes)
        candidates = prepare(identity=identity, facts=facts, delivery=delivery, payload=payload,
                             directory=root/'registry', api=api)
        expected = {registry_preflight.WEB, registry_preflight.PROTOCOL}
        if 'axiom-mcp.tgz' in files:
            expected.add(registry_preflight.MCP)
        if set(candidates) != expected:
            raise ValueError('Unexpected private registry scope')
        snapshot = {name:dict(item) for name, item in candidates.items()}
        def validate(name, path, version, candidate_identity):
            if (candidate_identity != identity or name not in snapshot or path != snapshot[name]['path']
                    or version != snapshot[name]['version']):
                raise ValueError('Registry candidate identity changed')
        recovery_state.tag_ref(identity, api)
        main = api('branches/main')['commit']['sha']
        if not re.fullmatch('[0-9a-f]{40}', main) or not trusted_run.ancestor(api, identity['sha'], main):
            raise ValueError('Release source left main')
        isolated = {key:os.environ.pop(key, None) for key in ('GH_TOKEN', 'AXIOM_SEALED_IDENTITY', 'WECOM_ROBOTS_KEY')}
        try:
            os.environ['NODE_AUTH_TOKEN'] = npm_token
            registry(identity=identity, facts=facts, candidates=candidates,
                     include_mcp='axiom-mcp.tgz' in files, validate=validate)
        finally:
            os.environ.pop('NODE_AUTH_TOKEN', None)
            for key, value in isolated.items():
                if value is not None:
                    os.environ[key] = value
        def copy_verified(_, target):
            target.mkdir(mode=0o700)
            for name in files:
                source = delivery/name
                if source.is_symlink() or not source.is_file():
                    raise ValueError('Delivery changed before GitHub publication')
                with source.open('rb') as inp, (target/name).open('xb') as out:
                    shutil.copyfileobj(inp, out)
        release_id = github_publish(identity=identity, facts=facts, payload=payload, directory=root/'github',
                                    api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes,
                                    restore=copy_verified, create=create, transport=transport)
        return release_id, hashlib.sha256(manifest).hexdigest()
    finally:
        os.environ['NODE_AUTH_TOKEN'] = npm_token


def main(environ):
    from tools.release import github_draft, github_read, github_upload, local_delivery, round_evidence, trusted_run
    if environ.get('AXIOM_AUTO_PUBLISH') != 'true' or environ.get('GITHUB_JOB') != 'publish-auto':
        raise ValueError('Untrusted publication entry')
    token = environ['GH_TOKEN']
    reader = github_read.GitHubRead(token)
    event = trusted_run.event_from_environment(environ)
    trusted_run.admit(event, 'publisher', api=reader.api)
    identity, facts = round_evidence.collect(event, api=reader.api)
    from tools.release import registry_preflight
    registry_preflight.verify_namespaces(reader.api, 'axiom-release-publish', environ.get('AXIOM_EMPTY_NAMESPACES', ''))
    temp = Path(environ['RUNNER_TEMP'])
    run = environ['GITHUB_RUN_ID']
    if not temp.is_absolute() or not temp.is_dir() or temp.is_symlink() or not re.fullmatch('[1-9][0-9]*', run):
        raise ValueError('Invalid publication staging scope')
    directory = temp/('axiom-publication-' + run)
    directory.mkdir(mode=0o700)
    try:
        release_id, digest = deliver(identity=identity, facts=facts, payload=json.loads(environ['DELIVERY_FILES']),
            directory=directory, api=reader.api, artifact_bytes=reader.artifact, asset_bytes=reader.asset,
            restore=local_delivery.unpack_delivery, create=github_draft.GitHubDraft(token).create,
            transport=lambda item:github_upload.GitHubUpload(item, token))
    finally:
        if directory.is_symlink():
            raise ValueError('Unexpected publication staging link')
        shutil.rmtree(directory)
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
            print('release_id=' + str(release_id), file=output)
            print('manifest_digest=' + digest, file=output)
    print('Verified private registry and GitHub release readback')


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except Exception:
        sys.exit('Automatic release stopped; reconcile the exact batch before retry')
