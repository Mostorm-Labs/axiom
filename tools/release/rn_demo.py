"""Prepare private RN consumer inputs. Published package gates stay in native_package."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile

from tools.release.consumer_package import IOS_FRAMEWORKS
from tools.release.demo_package import stage_react_native_sources
from tools.release.native_package import PLATFORMS, RN_TARGETS, copy_platform_payload
from tools.release.preview_package import sha256
from tools.release.version_identity import read_identity, render_sdk_files, validate_manifest

REPO = Path(__file__).resolve().parents[2]
COMMON = '@mostorm/axiom-react-native'


def read(path):
    return json.loads(path.read_text(encoding='utf-8'))


def check_files(directory, files, exclude):
    actual = {p.relative_to(directory).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in directory.rglob('*') if p.is_file() and p != directory / exclude}
    if not files or files != actual:
        raise ValueError(f'Unexpected or mismatched files in {directory}')


def stage_pair(packages, platform, output):
    """Copy the verified common and selected platform package into a new directory."""
    common = packages / 'rn-common'
    adapter = packages / ('rn-' + platform)
    base, native = (read(path / 'manifest.json') for path in (common, adapter))
    revision = base.get('source_revision', '')
    if (not re.fullmatch('[0-9a-f]{40}', revision) or revision != native.get('source_revision') or
            validate_manifest(base) != validate_manifest(native)):
        raise ValueError('Common and platform packages must have the same revision and build')
    if (base.get('format') != 'axiom-react-native-common-v1' or
            native.get('format') != 'axiom-react-native-platform-v1' or native.get('platform') != platform):
        raise ValueError('Unexpected React Native package format or platform')
    for directory, manifest, name in ((common, base, COMMON), (adapter, native, COMMON + '-' + platform)):
        package = read(directory / 'package.json')
        if (package['name'] != name or package['version'] != base['version'] or
                package['buildNumber'] != base['buildNumber']):
            raise ValueError(f'Incompatible package identity for {name}')
        check_files(directory, manifest['files'], 'manifest.json')
    if read(adapter / 'package.json')['dependencies'][COMMON] != base['version']:
        raise ValueError('Adapter requires a different common package')
    shutil.copytree(common, output / 'common')
    shutil.copytree(adapter, output / 'platform')
    return f"{base['sdk_version']} @ {revision}"


def stage_local(platform, installs, common, adapter):
    """Assemble development-only packages, including when testing uncommitted changes."""
    build = read_identity(REPO)
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=REPO, text=True).strip()
    roots = {}
    for install in installs:
        install = install.resolve(strict=True)
        manifest = read(install / 'native-manifest.json')
        target = manifest.get('target')
        if (manifest.get('format') != 'axiom-native-development-v1' or
                target not in RN_TARGETS[platform] or target in roots or
                manifest.get('source_revision') != revision or manifest.get('sdk_version') != build['displayVersion']):
            raise ValueError(f'Use matching {platform} native installs built from this checkout at {revision}')
        check_files(install, manifest['files'], 'native-manifest.json')
        if not (install / PLATFORMS[target][1]).exists() or not (install / 'include/axiom/native.h').is_file():
            raise ValueError(f'Incomplete {target} installation')
        roots[target] = install
    if not roots or (platform == 'ios' and roots.keys() != RN_TARGETS['ios']):
        raise ValueError('Supply one install per target, including both iOS device and simulator')
    stage_react_native_sources(REPO, common)
    render_sdk_files(REPO, common, build['buildNumber'], api_only=True)
    copy_platform_payload(REPO, platform, roots, adapter)
    for directory, suffix in ((common, ''), (adapter, '-' + platform)):
        src = REPO / ('sdk/react-native' + suffix)
        package = read(src / 'package.json')
        if (package['version'] != build['version'] or
                (suffix and package['dependencies'][COMMON] != build['version'])):
            raise ValueError('Source package and SDK version mismatch')
        package.update(private=True, buildNumber=build['buildNumber'])
        (directory / 'package.json').write_text(json.dumps(package, indent=2) + '\n', encoding='utf-8')
        shutil.copy2(src / 'README.md', directory)
    return f"{build['displayVersion']} @ {revision} (local development)"


def check_dependencies(host, platform):
    """Reject any registry fallback or shadowed adapter before npm ci."""
    expected = {COMMON: 'file:vendor/common', COMMON + '-' + platform: 'file:vendor/platform'}
    spec = read(host / 'package.json')
    lock = read(host / 'package-lock.json')['packages']
    version = read_identity(REPO)['version']
    for manifest in (spec, lock['']):
        if {k: v for k, v in manifest['dependencies'].items() if k.startswith('@mostorm/')} != expected:
            raise ValueError('Demo requires the local SDK pair')
    if {key for key in lock if 'node_modules/@mostorm/' in key} != {'node_modules/' + k for k in expected}:
        raise ValueError('Unexpected nested SDK dependency')
    for name, source in expected.items():
        entry = lock['node_modules/' + name]
        if (entry.get('resolved') != source or entry.get('version') != version or
                (name != COMMON and entry['dependencies'][COMMON] != version)):
            raise ValueError('Stale or remote Demo dependency')


def _plain_path(host, path, *, directory=False):
    """Validate every component below the host before opening an npm copy."""
    current = host
    for part in path.relative_to(host).parts:
        if part == '..':
            raise ValueError('Unsafe Demo SDK path')
        current = current / part
        info = current.lstat()
        file = current == path and not directory
        if (getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT or
                (file and (not stat.S_ISREG(info.st_mode) or info.st_nlink != 1)) or
                (not file and not stat.S_ISDIR(info.st_mode))):
            raise ValueError(f'Unsafe Demo SDK path: {current}')
    return path


def _runtime_paths(host, package, platform):
    # Headers live under include/axiom. Only a framework binary may be called
    # axiom; neither the header directory nor a misplaced file proves a runtime.
    if platform == 'ios':
        return {Path('native/apple') / framework / 'axiom' for framework in IOS_FRAMEWORKS}
    if platform == 'macos':
        return {Path('native/macos/axiom.framework/axiom')}
    if platform == 'windows':
        return {Path('native/windows') / PLATFORMS['windows-x64'][2]}
    # Local Android installs can supply either ABI or both. Require the same
    # nonempty set of known ABIs on both sides, with a real binary in each.
    lib = Path('native/android/lib')
    root = _plain_path(host, package / lib, directory=True)
    supplied = {p.name for p in root.iterdir()}
    allowed = {Path(PLATFORMS[t][2]).parent.name for t in RN_TARGETS['android']}
    if not supplied or not supplied <= allowed:
        raise ValueError('Unexpected Demo native runtime')
    return {lib / abi / 'libaxiom.so' for abi in supplied}


def check_installed(host, platform):
    """Check the actual npm copies before macOS bundle symlinks are restored."""
    if platform not in RN_TARGETS:
        raise ValueError('Unexpected Demo platform')
    for name, folder in ((COMMON, 'common'), (COMMON + '-' + platform, 'platform')):
        src = host / 'vendor' / folder
        dst = host / 'node_modules' / name
        if read(_plain_path(host, src / 'package.json')) != read(_plain_path(host, dst / 'package.json')):
            raise ValueError('Unexpected installed SDK package')
        if name == COMMON:
            files = ('src/index.ts', 'example.tsx')
        else:
            files = _runtime_paths(host, src, platform)
            if files != _runtime_paths(host, dst, platform):
                raise ValueError('Installed SDK differs from the local package')
        for relative in files:
            source = _plain_path(host, src / relative)
            installed = _plain_path(host, dst / relative)
            if sha256(source) != sha256(installed):
                raise ValueError('Installed SDK differs from the local package')


def prepare_vendor(host, platform, packages=None, installs=None):
    with tempfile.TemporaryDirectory(prefix='.assemble-', dir=host) as tmp:
        temp = Path(tmp)
        staged = temp / 'next'
        if packages is not None:
            identity = stage_pair(packages, platform, staged)
            revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=REPO, text=True).strip()
            manifest = read(staged / 'common/manifest.json')
            if (manifest['source_revision'] != revision or
                    manifest['sdk_version'] != read_identity(REPO)['displayVersion']):
                raise ValueError('Use a pair from the same checkout and Build')
        else:
            roots = installs or [REPO / 'out/demo-installs' / t for t in sorted(RN_TARGETS[platform])]
            identity = stage_local(platform, roots, staged / 'common', staged / 'platform')
        vendor = host / 'vendor'
        if vendor.is_symlink() or (vendor.exists() and any(p.name not in {'common', 'platform', '.DS_Store'}
                                                       for p in vendor.iterdir())):
            raise ValueError(f'Unmanaged files in {vendor}')
        if vendor.exists():
            vendor.rename(temp / 'previous')
        try:
            staged.rename(vendor)
        except OSError:
            if (temp / 'previous').exists():
                (temp / 'previous').rename(vendor)
            raise
        return identity


def restore_macos_framework(framework):
    """npm strips symlinks. Recreate the standard macOS bundle only in node_modules."""
    if (framework / 'Versions/Current').is_symlink():
        return
    if not (framework / 'Resources/Info.plist').is_file() or not (framework / 'axiom').is_file():
        raise ValueError('Incomplete axiom.framework')
    version = framework / 'Versions/A'
    version.mkdir(parents=True)
    (framework / 'Versions/Current').symlink_to('A', target_is_directory=True)
    for name in ('axiom', 'Resources', 'Headers', '_CodeSignature'):
        item = framework / name
        if item.exists():
            item.rename(version / name)
            if name != '_CodeSignature':
                item.symlink_to(Path('Versions/Current') / name, target_is_directory=name != 'axiom')
