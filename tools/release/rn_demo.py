"""Prepare private RN consumer inputs. Published package gates stay in native_package."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from tools.release.demo_package import stage_react_native_sources
from tools.release.native_package import PLATFORMS, RN_TARGETS, copy_platform_payload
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
        if package['version'] != build['version']:
            raise ValueError('Source package and SDK version mismatch')
        package.update(private=True, buildNumber=build['buildNumber'])
        (directory / 'package.json').write_text(json.dumps(package, indent=2) + '\n', encoding='utf-8')
        shutil.copy2(src / 'README.md', directory)
    return f"{build['displayVersion']} @ {revision} (local development)"


def download_pair(platform, output, offline=False):
    """Use the user's npm scope configuration. Never store credentials in the checkout."""
    import tarfile
    version = read_identity(REPO)['version']
    registry = read(REPO / 'sdk/react-native/package.json')['publishConfig']['registry']
    npm = shutil.which('npm') or 'npm'
    for suffix, folder in (('', 'rn-common'), ('-' + platform, 'rn-' + platform)):
        command = [npm, 'pack', f'{COMMON}{suffix}@{version}', '--registry', registry, '--ignore-scripts', '--json']
        if offline:
            command.append('--offline')
        result = json.loads(subprocess.check_output(command, text=True, cwd=output))
        with tarfile.open(output / result[0]['filename']) as tar:
            tar.extractall(output, filter='data')
        (output / 'package').rename(output / folder)


def prepare_vendor(host, platform, packages=None, installs=None, offline=False):
    with tempfile.TemporaryDirectory(prefix='.assemble-', dir=host) as tmp:
        temp = Path(tmp)
        staged = temp / 'next'
        if installs:
            identity = stage_local(platform, installs, staged / 'common', staged / 'platform')
        else:
            if packages is None:
                download_pair(platform, temp, offline)
                packages = temp
            identity = stage_pair(packages, platform, staged)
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
