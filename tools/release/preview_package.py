"""Shared archive, checksum and font staging helpers for release packaging."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import zipfile
from tools.release.version_identity import identity, manifest_identity


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def package_tree(stage, archive, required, revision, kind, version=None, build_number=0):
    stage, archive = Path(stage), Path(archive)
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('source revision must be a full Git SHA-1')
    if archive.exists() or (stage / 'manifest.json').exists():
        raise ValueError('refusing to overwrite a package or manifest')
    for item in required:
        path = stage / item
        if not path.is_file() or path.is_symlink() or not path.resolve().is_relative_to(stage.resolve()):
            raise ValueError(f'missing or invalid required file: {item}')
    paths = sorted(stage.rglob('*'))
    if any(path.is_symlink() for path in paths):
        raise ValueError('package input contains a symlink')
    files = [path for path in paths if path.is_file()]
    manifest = {'format': 'axiom-sdk-preview-v1', 'kind': kind,
                'source_revision': revision,
                'files': {path.relative_to(stage).as_posix(): sha256(path) for path in files}}
    if version is not None:
        manifest.update(manifest_identity(identity(version, build_number)))
    archive.parent.mkdir(parents=True, exist_ok=True)
    try:
        with zipfile.ZipFile(archive, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=6, allowZip64=True) as z:
            for path in files:
                z.write(path, path.relative_to(stage).as_posix())
            z.writestr('manifest.json', json.dumps(manifest, indent=2, sort_keys=True) + '\n')
        with zipfile.ZipFile(archive) as z:
            if z.testzip() is not None:
                raise ValueError('package archive failed integrity verification')
    except Exception:
        archive.unlink(missing_ok=True)
        raise


def copy_file(source, destination):
    if not source.is_file() or source.is_symlink():
        raise ValueError(f'missing required source: {source}')
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


PUBLISHED_IMPORTED_FONT_FILES = (
    'catalog.json',
    'Excalifont/Excalifont-Regular.ttf',
    'Excalifont/OFL.txt',
    'Excalifont/README.md',
    'Xiaolai/Xiaolai-Regular.ttf',
    'Xiaolai/OFL.txt',
    'Xiaolai/README.md',
)
NOTO_CJK_ASSET_DIR = 'fonts/noto-sans-cjk-sc'
NOTO_CJK_FILES = ('NotoSansCJKsc-Regular.otf', 'resource.json', 'LICENSE.txt', 'NOTICE.txt')
EXTERNAL_FONT_PAYLOAD = (*(f'{NOTO_CJK_ASSET_DIR}/{name}' for name in NOTO_CJK_FILES),
                         *(f'fonts/{name}' for name in PUBLISHED_IMPORTED_FONT_FILES))

def require_font_free_payload(names):
    suffixes = {'.otf', '.ttf', '.ttc', '.otc', '.woff', '.woff2', '.dfont'}
    embedded = sorted(name for name in names
                      if Path(name).suffix.lower() in suffixes or Path(name).name.lower() == 'axiom.data')
    if embedded:
        raise ValueError(f'font payload in SDK: {embedded}')


def stage_external_fonts(repo, destination):
    source = repo / 'assets/fonts/noto-sans-cjk-sc'
    for name in NOTO_CJK_FILES:
        copy_file(source / name, destination / NOTO_CJK_ASSET_DIR / name)
    copy_published_imported_fonts(repo / 'assets/fonts/imported', destination / 'fonts')


def copy_published_imported_fonts(source, destination):
    """Stage the runtime catalog, its faces and their notices."""
    source, destination = Path(source), Path(destination)
    for name in PUBLISHED_IMPORTED_FONT_FILES:
        copy_file(source / name, destination / name)
