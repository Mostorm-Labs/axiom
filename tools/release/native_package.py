"""Stage an isolated React Native consumer package from native SDK installs.

Staging is development delivery, never evidence of platform qualification.
No dependency archives or private Runtime headers belong in this package.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.release.preview_package import require_font_free_payload
from tools.release.android_host import stage_android_host
from tools.release.demo_package import stage_react_native_sources
from tools.release.version_identity import read_identity, manifest_identity, render_sdk_files, identity


PLATFORMS = {
    'android-arm64-v8a': ('android', 'lib/libaxiom.so', 'lib/arm64-v8a/libaxiom.so'),
    'android-x86_64': ('android', 'lib/libaxiom.so', 'lib/x86_64/libaxiom.so'),
    'macos-arm64': ('macos', 'lib/axiom.framework', 'axiom.framework'),
    'ios-arm64': ('ios', 'lib/axiom.framework', 'axiom.framework'),
    'ios-simulator-arm64': ('ios-simulator', 'lib/axiom.framework', 'axiom.framework'),
    'windows-x64': ('windows', 'bin/axiom.dll', 'bin/axiom.dll'),
}


# An iOS RN adapter ships both native SDK targets in one XCFramework.
RN_TARGETS = {
    'android': {'android-arm64-v8a', 'android-x86_64'},
    'windows': {'windows-x64'},
    'ios': {'ios-arm64', 'ios-simulator-arm64'},
    'macos': {'macos-arm64'},
}


def source_identity(repo):
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=repo, text=True).strip()
    dirty = bool(subprocess.check_output(['git', 'status', '--porcelain'], cwd=repo, text=True).strip())
    return revision, dirty


def validate_install(root, target, version, revision):
    if target not in PLATFORMS:
        raise ValueError('unknown native target: ' + target)
    root = Path(root).resolve(strict=True)
    _, binary, _ = PLATFORMS[target]
    required = [binary, 'include/axiom/native.h', 'licenses/skia/Skia.txt',
                'licenses/semantic/Protobuf.txt', 'share/axiom-native/version.json']
    if target == 'windows-x64':
        required += ['lib/axiom.lib', 'assets/icudtl.dat', 'include/axiom/api.h']
    if any(not (root / name).exists() for name in required):
        raise ValueError('incomplete native install: ' + target)
    native_version = json.loads((root / 'share/axiom-native/version.json').read_text())
    expected_build = read_identity(Path(__file__).resolve().parents[2])['buildNumber']
    if native_version['version'] != version or native_version.get('buildNumber') != expected_build:
        raise ValueError('native SDK version mismatch: ' + target)
    provenance_path = root / 'native-manifest.json'
    if not provenance_path.is_file():
        raise ValueError('native build provenance is required: ' + target)
    provenance = json.loads(provenance_path.read_text())
    if (provenance.get('format') != 'axiom-native-development-v1' or
            provenance.get('runtime_name') != 'axiom' or
            provenance.get('source_revision') != revision or provenance.get('target') != target or
            provenance.get('sdk_version') != identity(version, expected_build)['displayVersion'] or
            provenance.get('buildNumber') != expected_build or provenance.get('dirty') is not False):
        raise ValueError('native build provenance mismatch: ' + target)
    if not isinstance(provenance.get('nearhub_legacy_import'), bool):
        raise ValueError('native import feature provenance is required: ' + target)
    actual = {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in root.rglob('*') if p.is_file() and p != provenance_path}
    require_font_free_payload(actual)
    # GitHub artifact transport can materialize Apple framework symlinks as
    # regular files/directories. Keep the strict byte-for-byte install check
    # for ELF/DLL payloads, while Apple framework identity is validated below
    # through its required binary and package metadata.
    apple_framework = target in {'macos-arm64', 'ios-arm64', 'ios-simulator-arm64'}
    if not apple_framework and provenance.get('files') != actual:
        raise ValueError('native install bytes differ from build provenance: ' + target)
    public_headers = {'include/axiom/native.h'}
    if target == 'windows-x64':
        public_headers.add('include/axiom/api.h')
    for path in root.rglob('*'):
        name = path.relative_to(root).as_posix()
        if target == 'windows-x64' and path.suffix == '.dll' and name != 'bin/axiom.dll':
            raise ValueError('unexpected Windows runtime DLL: ' + name)
        if target.startswith('android-') and path.suffix == '.so' and name != binary:
            raise ValueError('unexpected Android runtime SO: ' + name)
        if path.suffix == '.a' or (path.suffix == '.lib' and name != 'lib/axiom.lib'):
            raise ValueError('internal archive in native install: ' + name)
        if name.startswith('include/') and name not in public_headers and path.is_file():
            raise ValueError('private header in native install: ' + name)
        if path.is_symlink() and not path.resolve().is_relative_to(root):
            raise ValueError('external symlink in native install: ' + name)
    return root


def import_feature(validated):
    features = {json.loads((root / 'native-manifest.json').read_text())['nearhub_legacy_import']
                for root in validated.values()}
    if len(features) != 1:
        raise ValueError('native import feature differs across platform slices')
    return features.pop()


def _stage_react_native(repo, installs, output, revision):
    repo, output = Path(repo), Path(output)
    if output.exists() or output.is_symlink() or not installs or not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('exact revision, native installs and a new output directory are required')
    if source_identity(repo) != (revision, False):
        raise ValueError('consumer sources must be clean at the exact native build revision')
    build = read_identity(repo)
    version = build['version']
    ios = set(installs) & {'ios-arm64', 'ios-simulator-arm64'}
    if ios and len(ios) != 2:
        raise ValueError('iOS delivery requires device and simulator installs')
    validated = {target: validate_install(root, target, version, revision) for target, root in installs.items()}
    nearhub_import = import_feature(validated)
    package = json.loads((repo / 'sdk/react-native/package.json').read_text())
    if (package['version'] != version or
            json.loads((repo / 'sdk/api/package.json').read_text())['version'] != version):
        raise ValueError('RN/API/native versions differ')
    # All admission checks precede output mutation.
    source = repo / 'sdk/react-native'
    for name in ('android', 'apple', 'native', 'windows'):
        shutil.copytree(source / name, output / name,
                        ignore=shutil.ignore_patterns('node_modules', 'build', '.gradle', '.cxx', '__tests__'))
    for name in ('AxiomReactNative.podspec', 'react-native.config.cjs', 'README.md', 'PACKAGING.md'):
        shutil.copy2(source / name, output / name)
    stage_android_host(repo, output / 'android/host')
    stage_react_native_sources(repo, output)
    package['buildNumber'] = build['buildNumber']
    render_sdk_files(repo, output, build['buildNumber'], api_only=True)
    package.update({'main': './src/index.ts', 'types': './src/index.ts',
                    'react-native': './src/index.ts',
                    'files': ['src/**', 'api/**', 'apple/**', 'android/**', 'windows/**',
                              'native/**', '*.podspec', 'react-native.config.cjs', 'README.md', 'example.tsx', 'manifest.json']})
    # Kept only for existing development fixtures. The publishable path is the
    # common package plus one platform package; this compatibility bundle must
    # never be published as a public consumer package.
    package['private'] = True
    (output / 'package.json').write_text(json.dumps(package, indent=2) + '\n')
    for target, root in validated.items():
        platform, source, destination = PLATFORMS[target]
        directory = output / 'native' / platform
        binary = directory / destination
        binary.parent.mkdir(parents=True, exist_ok=True)
        if (root / source).is_dir():
            shutil.copytree(root / source, binary, symlinks=True)
        else:
            shutil.copy2(root / source, binary)
        shutil.copytree(root / 'include', directory / 'include', dirs_exist_ok=True)
        shutil.copytree(root / 'licenses', output / 'native/licenses' / target)
        if target == 'windows-x64':
            (directory / 'lib').mkdir(exist_ok=True)
            shutil.copy2(root / 'lib/axiom.lib', directory / 'lib/axiom.lib')
            _copy_tree(root / 'assets/icudtl.dat', directory / 'assets/icudtl.dat')
    if ios:
        apple = output / 'native/apple'
        apple.mkdir()
        subprocess.run(['xcodebuild', '-create-xcframework',
                        '-framework', str(output / 'native/ios/axiom.framework'),
                        '-framework', str(output / 'native/ios-simulator/axiom.framework'),
                        '-output', str(apple / 'axiom.xcframework')], check=True)
        shutil.rmtree(output / 'native/ios')
        shutil.rmtree(output / 'native/ios-simulator')
    files = {p.relative_to(output).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in output.rglob('*') if p.is_file()}
    manifest = {'format': 'axiom-react-native-development-v1', 'source_revision': revision,
                **manifest_identity(build), 'targets': sorted(installs),
                'nearhub_legacy_import': nearhub_import, 'qualification': 'NOT_QUALIFIED', 'files': files}
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return manifest


def stage_react_native(repo, installs, output, revision):
    output = Path(output).resolve()
    if output.exists() or output.is_symlink():
        raise ValueError('refusing to overwrite consumer package')
    output.parent.mkdir(parents=True, exist_ok=True)
    # Keep incomplete framework assemblies out of the consumer destination.
    with tempfile.TemporaryDirectory(prefix='.axiom-stage-', dir=output.parent) as temp:
        staged = Path(temp) / 'package'
        result = _stage_react_native(repo, installs, staged, revision)
        staged.rename(output)
    return result


def _copy_tree(source, destination):
    if source.is_dir():
        shutil.copytree(source, destination, dirs_exist_ok=True, symlinks=True)
    elif source.is_file():
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)


def _stage_macos_npm_framework(source, destination):
    # npm omits framework symlinks. Package the canonical contents at the
    # bundle root and bind the Mach-O install name to that layout.
    canonical = source / 'Versions' / 'A'
    shutil.copytree(canonical if canonical.is_dir() else source, destination)
    subprocess.run(['install_name_tool', '-id', '@rpath/axiom.framework/axiom',
                    str(destination / 'axiom')], check=True)
    subprocess.run(['codesign', '--force', '--sign', '-', str(destination)], check=True)


def _package_files(root):
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in root.rglob('*') if p.is_file() and p.name != 'manifest.json'}


def _stage_react_native_common(repo, output, revision):
    """Stage the publishable shared TypeScript package without platform payloads."""
    repo, output = Path(repo), Path(output)
    if output.exists() or output.is_symlink() or not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('exact revision and a new output directory are required')
    if source_identity(repo) != (revision, False):
        raise ValueError('consumer sources must be clean at the exact revision')
    build = read_identity(repo)
    version = build['version']
    package = json.loads((repo / 'sdk/react-native/package.json').read_text())
    api_package = json.loads((repo / 'sdk/api/package.json').read_text())
    if package.get('version') != version or package.get('private') is not True:
        raise ValueError('shared React Native package metadata must be private and match the SDK')
    if api_package.get('version') != version:
        raise ValueError('shared API and React Native versions differ')
    output.mkdir(parents=True)
    stage_react_native_sources(repo, output)
    shutil.copy2(repo / 'sdk/react-native/README.md', output / 'README.md')
    package['buildNumber'] = build['buildNumber']
    render_sdk_files(repo, output, build['buildNumber'], api_only=True)
    package['files'] = ['src/**', 'api/**', 'README.md', 'example.tsx', 'manifest.json', 'package.json']
    package['private'] = True
    (output / 'package.json').write_text(json.dumps(package, indent=2) + '\n')
    manifest = {'format': 'axiom-react-native-common-v1', 'source_revision': revision,
                **manifest_identity(build), 'qualification': 'NOT_QUALIFIED',
                'files': _package_files(output)}
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return manifest


def stage_react_native_common(repo, output, revision):
    output = Path(output).resolve()
    if output.exists() or output.is_symlink():
        raise ValueError('refusing to overwrite consumer package')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.axiom-stage-', dir=output.parent) as temp:
        staged = Path(temp) / 'package'
        result = _stage_react_native_common(repo, staged, revision)
        staged.rename(output)
    return result


def _platform_config(platform):
    if platform == 'windows':
        return "module.exports={dependency:{platforms:{windows:{sourceDir:'./windows',projects:[{projectFile:'AxiomReactNative.vcxproj',directDependency:true}],cppHeaders:['winrt/MostormAxiom.h'],cppPackageProviders:['MostormAxiom::ReactPackageProvider']}}}};\n"
    if platform == 'android':
        return "module.exports={dependency:{platforms:{android:{sourceDir:'./android',packageImportPath:'import dev.mostorm.axiom.AxiomPackage;',packageInstance:'new AxiomPackage()'}}}};\n"
    return f"module.exports={{dependency:{{platforms:{{{platform}:{{podspecPath:'./AxiomReactNative.podspec'}}}}}}}};\n"


def _platform_podspec(platform):
    osx = "s.osx.vendored_frameworks = 'native/macos/axiom.framework'" if platform == 'macos' else ''
    ios = "s.ios.vendored_frameworks = 'native/apple/axiom.xcframework'" if platform == 'ios' else ''
    deployment = "s.platform = :ios, '17.0'" if platform == 'ios' else "s.platform = :osx, '15.0'"
    return f"require 'json'\npackage = JSON.parse(File.read(File.join(__dir__, 'package.json')))\nPod::Spec.new do |s|\n s.name = 'AxiomReactNative'\n s.version = package['version']\n s.summary = 'Axiom React Native {platform} adapter'\n s.homepage = 'https://github.com/Mostorm-Labs/axiom'\n s.author = 'Mostorm Labs'\n s.license = {{ :type => 'Proprietary', :text => 'See the matching SDK licenses directory.' }}\n s.source = {{ :git => 'https://github.com/Mostorm-Labs/axiom.git', :tag => \"v#{{s.version}}\" }}\n {deployment}\n s.source_files = 'apple/*.{{h,mm}}'\n s.private_header_files = 'apple/*.h'\n s.requires_arc = true\n {ios}\n {osx}\n s.frameworks = 'Metal', 'QuartzCore'\n s.{'ios.frameworks' if platform == 'ios' else 'osx.frameworks'} = '{'UIKit' if platform == 'ios' else 'AppKit'}'\n s.pod_target_xcconfig = {{ 'CLANG_CXX_LANGUAGE_STANDARD' => 'c++20', 'HEADER_SEARCH_PATHS' => '$(PODS_TARGET_SRCROOT)/native/include' }}\n install_modules_dependencies(s)\nend\n"


def _stage_react_native_platform(repo, platform, installs, output, revision):
    """Stage one local Demo adapter plus its matching axiom runtime."""
    repo, output = Path(repo), Path(output)
    if platform not in {'windows', 'android', 'ios', 'macos'}:
        raise ValueError('unknown React Native platform: ' + platform)
    if output.exists() or output.is_symlink() or not installs or not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('exact revision, native installs and a new output directory are required')
    if source_identity(repo) != (revision, False):
        raise ValueError('consumer sources must be clean at the exact revision')
    build = read_identity(repo)
    version = build['version']
    targets = set(installs)
    expected = RN_TARGETS[platform]
    if platform in {'windows', 'macos'} and targets != expected:
        raise ValueError(f'{platform} delivery requires exactly {sorted(expected)}')
    if platform == 'ios' and targets != expected:
        raise ValueError('iOS delivery requires device and simulator installs')
    if platform == 'android' and not targets <= expected:
        raise ValueError('Android delivery contains an unsupported ABI')
    validated = {target: validate_install(root, target, version, revision) for target, root in installs.items()}
    nearhub_import = import_feature(validated)
    common_package = json.loads((repo / 'sdk/react-native/package.json').read_text())
    platform_package = json.loads((repo / f'sdk/react-native-{platform}/package.json').read_text())
    if common_package.get('version') != version or common_package.get('private') is not True:
        raise ValueError('shared React Native package metadata must be private and match the SDK')
    if (platform_package.get('version') != version or
            platform_package.get('dependencies', {}).get('@mostorm/axiom-react-native') != version or
            platform_package.get('private') is not True):
        raise ValueError('platform and shared React Native versions differ')
    copy_platform_payload(repo, platform, validated, output)
    package = json.loads((repo / f'sdk/react-native-{platform}/package.json').read_text())
    package['version'] = version
    package['buildNumber'] = build['buildNumber']
    package['dependencies']['@mostorm/axiom-react-native'] = version
    package['files'] = [name for name in package.get('files', []) if name != 'manifest.json'] + ['manifest.json']
    (output / 'package.json').write_text(json.dumps(package, indent=2) + '\n')
    readme_platform = 'android' if platform.startswith('android-') else platform
    shutil.copy2(repo / f'sdk/react-native-{readme_platform}/README.md', output / 'README.md')
    manifest = {'format': 'axiom-react-native-platform-v1', 'platform': platform,
                'source_revision': revision, **manifest_identity(build), 'targets': sorted(targets),
                'runtime': 'axiom', 'adapter': 'consumer-built', 'nearhub_legacy_import': nearhub_import,
                'runtime_files': {
                    'windows': ['native/windows/bin/axiom.dll', 'native/windows/lib/axiom.lib'],
                    'android': sorted(str(p.relative_to(output)) for p in (output / 'native/android').rglob('libaxiom.so')),
                    'ios': ['native/apple/axiom.xcframework'],
                    'macos': ['native/macos/axiom.framework'],
                }[platform],
                'qualification': 'NOT_QUALIFIED', 'files': _package_files(output)}
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return manifest


def copy_platform_payload(repo, platform, validated, output, *, adapter=True):
    """Copy adapter and Runtime files after the caller validates its install set."""
    output.mkdir(parents=True)
    source_dir = repo / 'sdk/react-native'
    if platform == 'windows':
        _copy_tree(source_dir / 'windows', output / 'windows')
        _copy_tree(source_dir / 'src/specs', output / 'src/specs')
        (output / 'react-native.config.cjs').write_text(_platform_config(platform))
        runtime = output / 'native/windows'
        runtime.mkdir(parents=True)
        _copy_tree(validated['windows-x64'] / 'bin/axiom.dll', runtime / 'bin/axiom.dll')
        _copy_tree(validated['windows-x64'] / 'lib/axiom.lib', runtime / 'lib/axiom.lib')
        _copy_tree(validated['windows-x64'] / 'include', runtime / 'include')
        _copy_tree(validated['windows-x64'] / 'assets/icudtl.dat', runtime / 'assets/icudtl.dat')
        shutil.copytree(validated['windows-x64'] / 'licenses', output / 'native/licenses')
    elif platform == 'android':
        if adapter:
            _copy_tree(source_dir / 'android', output / 'android')
            _copy_tree(source_dir / 'src/specs', output / 'src/specs')
            (output / 'react-native.config.cjs').write_text(_platform_config(platform))
        stage_android_host(repo, output / 'android/host')
        for target, root in validated.items():
            _, _, destination = PLATFORMS[target]
            _copy_tree(root / PLATFORMS[target][1], output / 'native/android' / destination)
            _copy_tree(root / 'include', output / 'native/android/include')
        shutil.copytree(next(iter(validated.values())) / 'licenses', output / 'native/licenses')
    else:
        if adapter:
            _copy_tree(source_dir / 'apple', output / 'apple')
            _copy_tree(source_dir / 'src/specs', output / 'src/specs')
            (output / 'react-native.config.cjs').write_text(_platform_config(platform))
            (output / 'AxiomReactNative.podspec').write_text(_platform_podspec(platform))
        if platform == 'ios':
            apple = output / 'native/apple'; apple.mkdir(parents=True)
            subprocess.run(['xcodebuild', '-create-xcframework',
                            '-framework', str(validated['ios-arm64'] / 'lib/axiom.framework'),
                            '-framework', str(validated['ios-simulator-arm64'] / 'lib/axiom.framework'),
                            '-output', str(apple / 'axiom.xcframework')], check=True)
            _copy_tree(validated['ios-arm64'] / 'include', output / 'native/include')
            shutil.copytree(validated['ios-arm64'] / 'licenses', output / 'native/licenses')
        else:
            _stage_macos_npm_framework(validated['macos-arm64'] / 'lib/axiom.framework',
                                       output / 'native/macos/axiom.framework')
            _copy_tree(validated['macos-arm64'] / 'include', output / 'native/include')
            shutil.copytree(validated['macos-arm64'] / 'licenses', output / 'native/licenses')


def stage_react_native_platform(repo, platform, installs, output, revision):
    output = Path(output).resolve()
    if output.exists() or output.is_symlink():
        raise ValueError('refusing to overwrite consumer package')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.axiom-stage-', dir=output.parent) as temp:
        staged = Path(temp) / 'package'
        result = _stage_react_native_platform(repo, platform, installs, staged, revision)
        staged.rename(output)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--common', action='store_true', help='stage @mostorm/axiom-react-native')
    parser.add_argument('--platform', choices=('windows', 'android', 'ios', 'macos'))
    parser.add_argument('--install', action='append', metavar='TARGET=PATH')
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--revision', required=True)
    args = parser.parse_args()
    if bool(args.common) == bool(args.platform):
        parser.error('choose exactly one of --common or --platform')
    if args.common:
        if args.install:
            parser.error('--install is only valid with --platform')
        result = stage_react_native_common(args.repo, args.output, args.revision)
    else:
        if not args.install:
            parser.error('--platform requires at least one --install TARGET=PATH')
        try:
            installs = dict(v.split('=', 1) for v in args.install)
        except ValueError as error:
            parser.error(f'invalid --install: {error}')
        result = stage_react_native_platform(args.repo, args.platform, installs, args.output, args.revision)
    print(json.dumps({k: v for k, v in result.items() if k != 'files'}))
