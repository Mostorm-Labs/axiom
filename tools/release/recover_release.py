"""Resume only the authenticated original run's verified release batch."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from tools.release import (auto_release, batch_manifest, github_draft, github_read, github_upload, local_delivery,
                           recovery_admission, recovery_payload, registry_preflight)


def main(environ):
    if (environ.get('GITHUB_JOB') != 'resume' or environ.get('AXIOM_AUTO_RECOVERY') != 'true'
            or environ.get('GITHUB_EVENT_NAME') not in ('workflow_dispatch','push')):
        raise ValueError('Untrusted recovery entry')
    token = environ['GH_TOKEN']
    reader = github_read.GitHubRead(token)
    event = recovery_admission.event_from_environment(environ)
    identity, facts = recovery_admission.collect(event, api=reader.api)
    registry_preflight.verify_namespaces(reader.api, 'axiom-release-publish', environ.get('AXIOM_EMPTY_NAMESPACES', ''))
    checkout = subprocess.check_output(['git', '--no-replace-objects', 'rev-parse', 'HEAD'], text=True).strip()
    if checkout != identity['sha']:
        raise ValueError('Recovery checkout differs from original source')
    coordinates = registry_preflight.coordinates(Path.cwd())
    if (coordinates.get(registry_preflight.WEB) != identity['version']
            or coordinates.get(registry_preflight.PROTOCOL) != identity['version']):
        raise ValueError('Recovery source version differs')
    include_mcp = registry_preflight.MCP in coordinates
    payload, metadata = recovery_payload.collect(identity=identity, facts=facts, include_mcp=include_mcp,
                                                  api=reader.api, artifact_bytes=reader.artifact)
    identity = batch_manifest.with_notes(identity, payload)
    os.environ['AXIOM_BUILD_NUMBER'] = str(identity['build'])
    os.environ['INCLUDE_MCP'] = str(include_mcp).lower()
    os.environ['METADATA'] = metadata
    temp, run = Path(environ['RUNNER_TEMP']), environ['GITHUB_RUN_ID']
    if not temp.is_absolute() or not temp.is_dir() or temp.is_symlink() or not re.fullmatch('[1-9][0-9]*', run):
        raise ValueError('Invalid recovery staging scope')
    directory = temp/('axiom-publication-' + run)
    directory.mkdir(mode=0o700)
    try:
        release_id, digest = auto_release.deliver(identity=identity, facts=facts, payload=payload,
            directory=directory, api=reader.api, artifact_bytes=reader.artifact, asset_bytes=reader.asset,
            restore=local_delivery.unpack_delivery, create=github_draft.GitHubDraft(token).create,
            transport=lambda item:github_upload.GitHubUpload(item, token))
    finally:
        if directory.is_symlink(): raise ValueError('Unexpected recovery staging link')
        shutil.rmtree(directory)
    if environ.get('GITHUB_OUTPUT'):
        with open(environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as stream:
            print('release_id=' + str(release_id), file=stream)
            print('manifest_digest=' + digest, file=stream)
            print('delivery_files=' + json.dumps(payload, separators=(',', ':')), file=stream)
    print('::notice::Verified recovered batch ' + str(identity['run']) + '/' + str(identity['attempt']) +
          '/' + identity['sha'] + '/' + digest + '/' + str(release_id))
    print('Verified original registry and GitHub batch recovery')


if __name__ == '__main__':
    import sys
    try:
        main(os.environ)
    except recovery_payload.RecoveryUnavailable:
        sys.exit('Original batch artifacts are unavailable or expired. Inspect the original run and registry; '
                 'do not move the tag or overwrite a published version. Start a fresh Build only when all '
                 'publication coordinates are still unoccupied.')
    except Exception:
        sys.exit('Same-batch recovery stopped; reconcile the original batch')
