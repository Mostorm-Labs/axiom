"""Publish one authenticated batch through a narrow injectable GitHub transport.

Callers must derive identity and facts from live same-run job evidence. The
restore callback must authenticate and decrypt the exact producer packets.
The workflow entry is disabled until the complete multi-registry cutover.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import sys

from tools.release import batch_manifest, draft_start, package_inventory, parallel_policy, recovery_state, upload_resume


def publish(*, identity, facts, payload, directory, api, artifact_bytes, asset_bytes, restore, create, transport):
    if not parallel_policy.ready('publish', identity, facts):
        raise ValueError('Unverified release run')
    try:
        files = payload['files']
        expected = package_inventory.EXPECTED | {'SHA256SUMS', 'release.json'}
        if (not isinstance(files, dict) or not expected <= set(files)
                or set(files) - expected - {'axiom-mcp.tgz'}
                or any(not isinstance(value, str) or not re.fullmatch('[0-9a-f]{64}', value)
                       for value in files.values())):
            raise ValueError('Invalid verified delivery scope')
        digests = {name:files[name] for name in expected}
        root = Path(directory)
        if root.exists() or root.is_symlink() or not root.parent.is_dir() or root.parent.is_symlink():
            raise ValueError('Invalid delivery staging path')
        restore(payload, root)
        if (not root.is_dir() or root.is_symlink()
                or {p.name for p in root.iterdir()} != set(files)):
            raise ValueError('Unexpected restored delivery scope')
        optional = root/'axiom-mcp.tgz'
        if 'axiom-mcp.tgz' in files:
            if optional.is_symlink() or not optional.is_file():
                raise ValueError('Missing optional package')
            with optional.open('rb') as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != files['axiom-mcp.tgz']:
                    raise ValueError('Optional package changed')
        manifest = root/batch_manifest.NAME
        data = batch_manifest.write_verified(root, manifest, identity=identity, digests=digests, expected=expected)
        state = draft_start.establish(identity=identity, facts=facts, digests=digests, expected=expected,
                                     api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes, create=create)
        release_id = state['release']['id']
        writer = transport(release_id)
        def read_state():
            current = recovery_state.collect(identity=identity, facts=facts, digests=digests, expected=expected,
                                             api=api, artifact_bytes=artifact_bytes, asset_bytes=asset_bytes)
            if current['release']['id'] != release_id:
                raise ValueError('Release identity changed')
            return current
        full = digests | {batch_manifest.NAME:hashlib.sha256(data).hexdigest()}
        upload_resume.execute(directory=root, identity=identity, facts=facts, digests=full,
                              expected=set(full), read_state=read_state, upload=writer.upload, publish=writer.publish)
        return release_id
    except (KeyError, TypeError, AttributeError) as error:
        raise ValueError('Malformed automatic GitHub delivery') from error


def main(environ):
    from tools.release import github_draft, github_read, github_upload, local_delivery, round_evidence, trusted_run
    if environ.get('AXIOM_AUTO_PUBLISH') != 'true' or environ.get('GITHUB_JOB') != 'publish-auto':
        raise ValueError('Untrusted publication entry')
    token = environ['GH_TOKEN']
    reader = github_read.GitHubRead(token)
    event = trusted_run.event_from_environment(environ)
    trusted_run.admit(event, 'publisher', api=reader.api)
    identity, facts = round_evidence.collect(event, api=reader.api)
    release_id = publish(identity=identity, facts=facts, payload=json.loads(environ['DELIVERY_FILES']),
                         directory=Path('release-assets'), api=reader.api,
                         artifact_bytes=reader.artifact, asset_bytes=reader.asset,
                         restore=local_delivery.unpack_delivery, create=github_draft.GitHubDraft(token).create,
                         transport=lambda item:github_upload.GitHubUpload(item, token))
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as output:
            print('release_id=' + str(release_id), file=output)
    print('Verified same-batch GitHub release and readback')


if __name__ == '__main__':
    try:
        main(os.environ)
    except Exception:
        sys.exit('Automatic GitHub delivery stopped; reconcile the exact batch before retry')
