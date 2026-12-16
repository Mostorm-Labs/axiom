"""Prepare an immutable, verified Web release asset for private npm publication.

No credentials are read here. The tag-only Actions publication step supplies its
GitHub Secret to npm; PR builds only validate/pack the consumer payload.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.release.consumer_package import JS_REQUIRED, require_sdk_only
from tools.release.preview_package import require_font_free_payload, sha256
from tools.release.version_identity import SEMVER, validate_manifest, identity

PACKAGE_NAME = '@mostorm/axiom'
REGISTRY = 'http://npm.nearhub.cc/'
WEB_PREVIEW_TAG = 'web-preview'
PREVIEW_VERSION = rf'{SEMVER}-web\.([1-9][0-9]*)\.([1-9][0-9]*)'


def prepare_package(archive, output, revision):
    archive, output = Path(archive), Path(output)
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('source identity must be an exact commit')
    if output.exists() or output.is_symlink():
        raise ValueError('refusing to overwrite existing work')
    with zipfile.ZipFile(archive) as z:
        members = z.infolist()
        names = [member.filename for member in members]
        if len(names) != len(set(names)) or len(names) > 5000:
            raise ValueError('duplicate or excessive archive entries')
        if sum(member.file_size for member in members) > 1024**3:
            raise ValueError('oversized npm payload')
        for member in members:
            name = member.filename
            path = PurePosixPath(name)
            mode = member.external_attr >> 16
            if (not name or '\\' in name or ':' in name or path.is_absolute() or
                    '..' in path.parts or path.as_posix() != name or member.is_dir() or
                    stat.S_IFMT(mode) not in (0, stat.S_IFREG)):
                raise ValueError('unsafe archive entry')
            if any(part.lower() == '.npmrc' or part.lower().startswith('.env') for part in path.parts):
                raise ValueError('credentials/configuration in npm payload')
        manifest = json.loads(z.read('manifest.json'))
        if (manifest.get('format') != 'axiom-sdk-preview-v1' or
                manifest.get('kind') != 'js-sdk' or manifest.get('source_revision') != revision):
            raise ValueError('release identity mismatch')
        if set(manifest['files']) != set(names) - {'manifest.json'}:
            raise ValueError('manifest file set mismatch')
        require_sdk_only(names)
        if set(JS_REQUIRED) - set(names):
            raise ValueError('missing required Web SDK assets')
        require_font_free_payload(names)
        for name, digest in manifest['files'].items():
            with z.open(name) as stream:
                actual = hashlib.file_digest(stream, 'sha256').hexdigest()
            if actual != digest:
                raise ValueError('release member hash mismatch: ' + name)
        package = json.loads(z.read('package.json'))
        if package.get('name') != PACKAGE_NAME or package.get('private') is not False:
            raise ValueError('npm scope/name/private policy mismatch')
        if package.get('publishConfig') != {'access': 'restricted', 'registry': REGISTRY, 'tag': 'latest'}:
            raise ValueError('npm registry/tag policy mismatch')
        if package.get('scripts'):
            raise ValueError('lifecycle scripts are forbidden in this consumer payload')
        build = validate_manifest(manifest)
        version = package.get('version', '')
        if identity(version, package.get('buildNumber')) != build:
            raise ValueError('release npm version/buildNumber mismatch')
        if 'manifest.json' not in package.get('files', []):
            raise ValueError('npm whitelist must retain release provenance')
        # No output mutation until all identity, hash and package-policy checks pass.
        output.mkdir(parents=True)
        for name in names:
            target = output.joinpath(*PurePosixPath(name).parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            with z.open(name) as source, target.open('xb') as destination:
                shutil.copyfileobj(source, destination)
    return {'name': PACKAGE_NAME, **build, 'registry': REGISTRY,
            'tag': 'latest', 'source_revision': revision}


def prepare_web_preview(archive, output, revision, build_number, run_id, run_attempt):
    if not re.fullmatch(r'[1-9][0-9]*', run_id) or run_attempt != '1':
        raise ValueError('Web preview packaging requires a fresh GitHub Actions run')
    release = prepare_package(archive, output, revision)
    if build_number < 1 or release['buildNumber'] != build_number:
        raise ValueError('Web preview must use this run’s verified SDK build number')

    package_path = output / 'package.json'
    manifest_path = output / 'manifest.json'
    package = json.loads(package_path.read_text(encoding='utf-8'))
    version = f"{release['version']}-web.{run_id}.{run_attempt}"
    package['version'] = version
    package['publishConfig']['tag'] = WEB_PREVIEW_TAG
    package_path.write_text(json.dumps(package, indent=2) + '\n', encoding='utf-8')

    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    manifest['files']['package.json'] = sha256(package_path)
    manifest['npm_preview'] = {'name': PACKAGE_NAME, 'version': version, 'tag': WEB_PREVIEW_TAG,
                               'run_id': run_id, 'run_attempt': run_attempt,
                               'source_archive_sha256': sha256(archive)}
    manifest_path.write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    return version


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--revision', required=True)
    args = parser.parse_args()
    print(json.dumps(prepare_package(args.archive, args.output, args.revision)))
