"""Consumer-only SDK packages. No component or dependency archives are shipped."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import stat
import sys
import tempfile
import zipfile
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.release.preview_package import (
    EXTERNAL_FONT_PAYLOAD,
    copy_file, package_tree, require_font_free_payload, sha256, stage_external_fonts,
)
from tools.release.version_identity import read_identity, manifest_identity, validate_manifest
from tools.release.android_host import ANDROID_HOST_FILES
from tools.release.web_package import JS_REQUIRED, validate_js_features
from tools.release.demo_package import (
    WEB_DEMO_REQUIRED, WINDOWS_EXAMPLE, stage_web_demo, stage_windows_example,
)

NATIVE_REQUIRED=('bin/axiom.dll','lib/axiom.lib','include/axiom/api.h','include/axiom/axiom.hpp',
 'include/axiom/detail/json.hpp','lib/cmake/AxiomSDK/AxiomSDKConfig.cmake',
 'bin/share/axiom/icudtl.dat',
 'licenses/semantic/Protobuf.txt','licenses/semantic/Abseil.txt','licenses/skia/Skia.txt',
 'licenses/nlohmann-json/LICENSE.MIT')
NATIVE_SDK_COMMON = {
    'README.md', 'include/axiom/native.h',
    'licenses/skia/Skia.txt', 'licenses/semantic/Protobuf.txt', 'licenses/semantic/Abseil.txt',
    'licenses/nlohmann-json/LICENSE.MIT',
}
IOS_FRAMEWORKS = tuple(f'axiom.xcframework/{slice_id}/axiom.framework'
                       for slice_id in ('ios-arm64', 'ios-arm64-simulator'))
NATIVE_SDK_PAYLOADS = {
    'ios': {'axiom.xcframework/Info.plist',
            *(f'{framework}/{name}' for framework in IOS_FRAMEWORKS
              for name in ('axiom', 'Headers/native.h', 'Info.plist'))},
    'macos': {'axiom.framework/axiom', 'axiom.framework/Headers/native.h', 'axiom.framework/Resources/Info.plist'},
    'android-arm64-v8a': {'lib/arm64-v8a/libaxiom.so'},
    'android-x86_64': {'lib/x86_64/libaxiom.so'},
}
NATIVE_PLATFORM_TARGETS = {
    'ios': {'ios-arm64', 'ios-simulator-arm64'},
    'macos': {'macos-arm64'},
    'android': {'android-arm64-v8a', 'android-x86_64'},
}


def validate_native_sdk_files(target, names):
    require_font_free_payload(names)
    required = NATIVE_SDK_COMMON | NATIVE_SDK_PAYLOADS[target]
    if target.startswith('android-'):
        required.update('android/' + name for name in ANDROID_HOST_FILES)
    missing = required - names
    if missing:
        raise ValueError(f'incomplete native SDK for {target}: {sorted(missing)}')
    signed_frameworks = {'ios': IOS_FRAMEWORKS, 'macos': ('axiom.framework',)}.get(target, ())
    signatures = {f'{framework}/_CodeSignature/CodeResources' for framework in signed_frameworks}
    unexpected = {name for name in names - required - signatures
                  if not (name.startswith('licenses/') and Path(name).suffix in {'.txt', '.MIT'})}
    if unexpected:
        raise ValueError(f'unexpected native SDK files for {target}: {sorted(unexpected)}')


def package_native(packages, output, repo, revision):
    """Package the verified, native-only payload staged after both producers succeeded."""
    if output.exists() or output.is_symlink():
        raise ValueError('refusing to overwrite native SDK archives')
    build = read_identity(repo)
    manifests = {}
    import_features = set()
    for platform, targets in NATIVE_PLATFORM_TARGETS.items():
        package_root = packages / f'payload-{platform}'
        manifest = json.loads((package_root / 'manifest.json').read_text(encoding='utf-8'))
        if (manifest.get('format') != 'axiom-native-payload-v1' or
                manifest.get('platform') != platform or manifest.get('source_revision') != revision or
                set(manifest.get('targets', [])) != targets or validate_manifest(manifest) != build):
            raise ValueError(f'native package identity mismatch: {platform}')
        if not isinstance(manifest.get('nearhub_legacy_import'), bool):
            raise ValueError(f'native import feature provenance is required: {platform}')
        import_features.add(manifest['nearhub_legacy_import'])
        manifests[platform] = manifest['files']
    if len(import_features) != 1:
        raise ValueError('native import feature differs across platforms')

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.axiom-native-sdk-', dir=output.parent) as temp:
        root = Path(temp)
        archives = root / 'archives'
        for target in NATIVE_SDK_PAYLOADS:
            platform = 'android' if target.startswith('android-') else target
            files = manifests[platform]
            package_root = (packages / f'payload-{platform}').resolve()
            stage = root / target
            framework_prefix = {'ios': 'native/apple/', 'macos': 'native/macos/'}.get(platform)
            sources = {name.removeprefix('native/'): name for name in files
                       if name.startswith(('native/assets/', 'native/licenses/'))}
            if framework_prefix:
                sources.update({name.removeprefix(framework_prefix): name for name in files
                                if name.startswith(framework_prefix)})
                sources['include/axiom/native.h'] = 'native/include/axiom/native.h'
            else:
                library, = NATIVE_SDK_PAYLOADS[target]
                sources[library] = 'native/android/' + library
                sources['include/axiom/native.h'] = 'native/android/include/axiom/native.h'
                sources.update({'android/' + name: 'android/host/' + name for name in ANDROID_HOST_FILES})
            names = set(sources) | {'README.md'}
            validate_native_sdk_files(target, names)
            for destination, name in sources.items():
                source = package_root / name
                if ('\\' in name or '..' in Path(name).parts or
                        not source.resolve().is_relative_to(package_root)):
                    raise ValueError(f'unsafe native package path: {platform}/{name}')
                if not source.is_file() or name not in files or sha256(source) != files[name]:
                    raise ValueError(f'native package file hash mismatch: {platform}/{name}')
                copy_file(source, stage / destination)
            copy_file(repo / 'sdk/native/standalone-sdk.md', stage / 'README.md')
            package_tree(stage, archives / f'axiom-sdk-{target}.zip', names, revision, f'{target}-sdk',
                         version=build['version'], build_number=build['buildNumber'])
        archives.rename(output)


def require_sdk_only(names):
    leaked = sorted(name for name in names if name in WEB_DEMO_REQUIRED
                    or name.startswith(('example/', 'demo-', 'api/demo-', 'font-assets/', 'fonts/', 'verification/')))
    if leaked:
        raise ValueError(f'Demo files in SDK: {leaked}')


def validate_native_payload(prefix):
    require_font_free_payload(path.relative_to(prefix).as_posix() for path in prefix.rglob('*') if path.is_file())
    libs={p.relative_to(prefix).as_posix() for p in prefix.rglob('*.lib')}
    if libs-{'lib/axiom.lib'} or list(prefix.rglob('*.a')) or (prefix/'dependencies').exists():
        raise ValueError('internal archives/dependency SDKs in consumer payload')
    if {p.relative_to(prefix).as_posix() for p in prefix.rglob('*.dll')}-{'bin/axiom.dll'}:
        raise ValueError('internal dependency DLLs in consumer payload')
    missing=[name for name in NATIVE_REQUIRED if not (prefix/name).is_file()]
    if missing:raise ValueError('missing consumer assets: '+', '.join(missing))

def package(platform,prefix,demo,repo,output,revision):
    output.mkdir(parents=True,exist_ok=True)
    build=read_identity(repo);version=build['version']
    assets=[]
    with tempfile.TemporaryDirectory(prefix='axiom-consumer-package-') as tmp:
        root=Path(tmp)
        if platform=='windows':
            validate_native_payload(prefix)
            stage=root/'sdk';shutil.copytree(prefix,stage)
            shutil.copy2(repo/'sdk/windows/README.md',stage/'README.md')
            name='axiom-sdk-windows.zip';required=[*NATIVE_REQUIRED,'README.md'];kind='windows-sdk'
        else:
            stage=root/'sdk';shutil.copytree(prefix/'js',stage)
            require_font_free_payload(path.relative_to(stage).as_posix() for path in stage.rglob('*') if path.is_file())
            metadata=json.loads((stage/'package.json').read_text())
            if metadata['version']!=version or metadata.get('buildNumber')!=build['buildNumber']:raise ValueError('JS version/build mismatch')
            js_required=validate_js_features(metadata, (p.relative_to(stage).as_posix() for p in stage.rglob('*') if p.is_file()))
            name='axiom-sdk-js.zip';required=list(js_required);kind='js-sdk'
        require_sdk_only(path.relative_to(stage).as_posix() for path in stage.rglob('*') if path.is_file())
        package_tree(stage,output/name,required,revision,kind,version=version,build_number=build['buildNumber']);assets.append(output/name)
        app=root/'demo'
        if platform=='windows':
            shutil.copytree(demo, app)
            stage_windows_example(repo, app / 'example')
            shutil.copytree(prefix/'licenses',app/'licenses')
            required=['axiom_example.exe','axiom.dll','icudtl.dat',
                      *('example/' + name for name in WINDOWS_EXAMPLE),
                      *(f'share/axiom/{name}' for name in EXTERNAL_FONT_PAYLOAD)]
            (app/'README.md').write_text('Axiom DLL demo. Run axiom_example.exe. Keep DLL, ICU, share/ and licenses/ together. Tools/Create/Edit/Image/Text format/Font menus exercise the public SDK. Native IME/touch still require physical validation.\n',encoding='utf-8')
        else:
            stage_web_demo(repo, stage, app)
            required = [*js_required, *WEB_DEMO_REQUIRED]
        name=f'axiom-demo-{platform}.zip'
        package_tree(app,output/name,required,revision,platform+'-demo',version=version,build_number=build['buildNumber']);assets.append(output/name)
    return assets


def package_fonts(repo, output, revision):
    build = read_identity(repo)
    with tempfile.TemporaryDirectory(prefix='axiom-external-fonts-') as temp:
        stage = Path(temp)
        stage_external_fonts(repo, stage)
        package_tree(stage, output / 'axiom-font-assets.zip', EXTERNAL_FONT_PAYLOAD, revision, 'font-resources',
                     version=build['version'], build_number=build['buildNumber'])


def verify_demo_pairs(payloads, js_required=JS_REQUIRED):
    requirements = {
        'js-sdk': js_required,
        'web-demo': WEB_DEMO_REQUIRED,
        'windows-sdk': ('bin/axiom.dll', 'bin/share/axiom/icudtl.dat'),
        'windows-demo': ('axiom_example.exe', 'axiom.dll', 'icudtl.dat',
                         *('example/' + name for name in WINDOWS_EXAMPLE)),
    }
    for kind, required in requirements.items():
        missing = set(required) - payloads[kind].keys()
        if missing:
            raise ValueError(f'incomplete {kind}: {sorted(missing)}')
    for name, digest in payloads['js-sdk'].items():
        if payloads['web-demo'].get(name) != digest:
            raise ValueError(f'Web Demo and SDK differ: {name}')
    for sdk, demo in (('bin/axiom.dll', 'axiom.dll'), ('bin/share/axiom/icudtl.dat', 'icudtl.dat')):
        if payloads['windows-sdk'][sdk] != payloads['windows-demo'][demo]:
            raise ValueError(f'Windows Demo and SDK differ: {demo}')
    for name, digest in payloads['font-resources'].items():
        if (payloads['web-demo'].get(name) != digest or
                payloads['windows-demo'].get('share/axiom/' + name) != digest):
            raise ValueError(f'Demo and shared font assets differ: {name}')


def verify_native_release_archives(directory, revision, expected_build):
    """Verify all four native SDK ZIPs, their manifests, exact file sets and member hashes."""
    native_targets = {f'axiom-sdk-{target}.zip': target for target in NATIVE_SDK_PAYLOADS}
    actual = {path.name: path for path in directory.iterdir()}
    if set(actual) != set(native_targets):
        raise ValueError(f'wrong native release assets: {sorted(actual)}')
    for name, target in sorted(native_targets.items()):
        path = actual[name]
        if path.is_symlink() or not path.is_file():
            raise ValueError(f'unsafe native archive path: {name}')
        with zipfile.ZipFile(path) as archive:
            members = archive.namelist()
            if len(set(members)) != len(members) or any(
                    entry.filename.startswith('/') or '..' in Path(entry.filename).parts or
                    '\\' in entry.filename or stat.S_ISLNK(entry.external_attr >> 16)
                    for entry in archive.infolist()):
                raise ValueError(f'unsafe archive: {name}')
            if 'manifest.json' not in members:
                raise ValueError(f'missing manifest: {name}')
            manifest = json.loads(archive.read('manifest.json'))
            asset_build = validate_manifest(manifest)
            if manifest.get('source_revision') != revision or manifest.get('kind') != f'{target}-sdk':
                raise ValueError(f'release source or package kind mismatch: {name}')
            if asset_build != expected_build:
                raise ValueError(f'SDK release identity differs from the current build: {name}')
            files = manifest.get('files')
            if not isinstance(files, dict) or set(files) != set(members) - {'manifest.json'}:
                raise ValueError(f'manifest file set mismatch: {name}')
            validate_native_sdk_files(target, set(files))
            require_font_free_payload(files)
            require_sdk_only(files)
            for member, digest in sorted(files.items()):
                if not isinstance(digest, str) or len(digest) != 64 or any(c not in '0123456789abcdef' for c in digest):
                    raise ValueError(f'invalid member digest: {name}/{member}')
                with archive.open(member) as contents:
                    if hashlib.file_digest(contents, 'sha256').hexdigest() != digest:
                        raise ValueError(f'member hash mismatch: {name}/{member}')


def verify_release(directory, revision, expected_build=None):
    expected = {
        'axiom-sdk-windows.zip': 'windows-sdk',
        'axiom-sdk-js.zip': 'js-sdk',
        'axiom-demo-windows.zip': 'windows-demo',
        'axiom-demo-web.zip': 'web-demo',
        'axiom-font-assets.zip': 'font-resources',
    }
    native_targets = {f'axiom-sdk-{target}.zip': target for target in NATIVE_SDK_PAYLOADS}
    expected.update({name: f'{target}-sdk' for name, target in native_targets.items()})
    actual = {path.name: path for path in directory.glob('*.zip')}
    if set(actual) != set(expected):
        raise ValueError(f'wrong consumer release assets: {sorted(actual)}')

    build = None
    payloads = {}
    js_required = JS_REQUIRED
    for name, path in actual.items():
        with zipfile.ZipFile(path) as archive:
            members = archive.namelist()
            if len(set(members)) != len(members) or any(
                    entry.filename.startswith('/') or '..' in Path(entry.filename).parts or
                    '\\' in entry.filename or stat.S_ISLNK(entry.external_attr >> 16)
                    for entry in archive.infolist()):
                raise ValueError(f'unsafe archive: {name}')
            manifest = json.loads(archive.read('manifest.json'))
            asset_build = validate_manifest(manifest)
            if manifest.get('source_revision') != revision or manifest.get('kind') != expected[name]:
                raise ValueError(f'release source or package kind mismatch: {name}')
            if build is not None and build != asset_build:
                raise ValueError(f'SDK release versions differ: {name}')
            build = asset_build
            if expected_build is not None and build != expected_build:
                raise ValueError(f'SDK release identity differs from the current build: {name}')

            files = manifest['files']
            payloads[expected[name]] = files
            if set(files) != set(members) - {'manifest.json'}:
                raise ValueError(f'manifest file set mismatch: {name}')
            if name in native_targets:
                validate_native_sdk_files(native_targets[name], set(files))
            if name.startswith('axiom-sdk-'):
                require_font_free_payload(files)
                require_sdk_only(files)
            if name == 'axiom-font-assets.zip' and set(files) != set(EXTERNAL_FONT_PAYLOAD):
                raise ValueError('invalid external font payload')
            if name == 'axiom-sdk-windows.zip':
                if {member for member in members if member.endswith(('.lib', '.a'))} != {'lib/axiom.lib'}:
                    raise ValueError('internal archives leaked')
                if any(member.startswith('dependencies/') for member in members):
                    raise ValueError('dependency SDK leaked')
            if name in ('axiom-sdk-js.zip', 'axiom-demo-web.zip'):
                npm = json.loads(archive.read('package.json'))
                if npm['version'] != build['version'] or npm.get('buildNumber') != build['buildNumber']:
                    raise ValueError(f'npm version/build mismatch: {name}')
                required = validate_js_features(npm, members)
                if name == 'axiom-sdk-js.zip':
                    js_required = required
            for member, digest in files.items():
                with archive.open(member) as contents:
                    if hashlib.file_digest(contents, 'sha256').hexdigest() != digest:
                        raise ValueError(f'member hash mismatch: {name}/{member}')

    verify_demo_pairs(payloads, js_required)
    hashes = {name: sha256(path) for name, path in sorted(actual.items())}
    checksums = ''.join(f'{digest}  {name}\n' for name, digest in hashes.items())
    (directory / 'SHA256SUMS').write_text(checksums, encoding='ascii')
    record = {'format': 'axiom-consumer-release-v1', 'source_revision': revision,
              **manifest_identity(build), 'assets': hashes}
    (directory / 'release.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')

if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument('--verify-release', type=Path)
    action.add_argument('--package-native', type=Path)
    action.add_argument('--package-fonts', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--revision', required=True)
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[2]
    if args.package_native:
        if not args.output:
            parser.error('--package-native requires --output')
        package_native(args.package_native, args.output, repo, args.revision)
    elif args.package_fonts:
        package_fonts(repo, args.package_fonts, args.revision)
    else:
        verify_release(args.verify_release, args.revision, read_identity(repo))
