#!/usr/bin/env python3
"""Build, independently exercise, and package one locked Axiom SDK release target."""
import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import zipfile
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.semantic.cmake_consumer import consumer_cmake_arguments
from tools.release.preview_package import sha256, stage_external_fonts
from tools.release.consumer_package import JS_REQUIRED, package as build_consumer_assets, require_sdk_only
from tools.release.npm_publish import prepare_web_preview
from tools.release.version_identity import ci_build_number, read_identity, require_fresh_build, unqualified_check


def run(args, env=None):
    print('COMMAND', json.dumps([str(arg) for arg in args]), flush=True)
    subprocess.run([str(arg) for arg in args], env=env, check=True)


def emsdk_node(emsdk):
    root = emsdk / 'node/24.19.0_64bit'
    if os.name == 'nt':
        return root / 'node.exe', root / 'node_modules/npm/bin/npm-cli.js'
    return root / 'bin/node', root / 'lib/node_modules/npm/bin/npm-cli.js'


def verify_js_bundle(archive, demo_archive, env, emsdk, chrome, revision, npm_preview_dir=None):
    with tempfile.TemporaryDirectory(prefix='axiom-js-package-') as temp:
        root = Path(temp).resolve()
        with zipfile.ZipFile(archive) as package:
            package.extractall(root)
        node, npm = emsdk_node(emsdk)
        verifier = Path(__file__).resolve().parents[2] / 'verification/sdk_js/verify_browser.mjs'
        evidence=Path(env.get('AXIOM_VERIFICATION_OUTPUT_DIR',root/'evidence'))
        evidence.mkdir(parents=True,exist_ok=True)
        run([node, verifier, root, chrome,evidence/'zip-browser.json'], env)
        # Exercise npm's actual publish whitelist, rather than only the ZIP.
        # This remains a local pack operation; it does not publish the package.
        package_root = root
        preview_version = None
        if npm_preview_dir is not None:
            package_root = root / 'web-preview'
            preview_version = prepare_web_preview(
                archive, package_root, revision, ci_build_number(env),
                env['GITHUB_RUN_ID'], env['GITHUB_RUN_ATTEMPT'])
        packed = root / 'npm-packed'
        packed.mkdir()
        command = [node, npm, 'pack',
                   '--ignore-scripts', '--json', '--pack-destination', packed]
        print('COMMAND', json.dumps([str(arg) for arg in command]), flush=True)
        result = subprocess.run([str(arg) for arg in command], cwd=package_root, env=env,
                                text=True, capture_output=True, check=False)
        print(result.stdout, flush=True)
        if result.stderr:
            print(result.stderr, file=sys.stderr, flush=True)
        result.check_returncode()
        entries = json.loads(result.stdout)
        if len(entries) != 1:
            raise RuntimeError('npm must produce exactly one SDK package')
        filename = entries[0]['filename']
        if Path(filename).name != filename:
            raise RuntimeError('invalid npm package filename')
        extracted = packed / 'extracted'
        with tarfile.open(packed / filename) as package:
            package.extractall(extracted, filter='data')
        consumer = extracted / 'package'
        require_sdk_only(p.relative_to(consumer).as_posix() for p in consumer.rglob('*') if p.is_file())
        if preview_version is not None:
            if filename != f'mostorm-axiom-{preview_version}.tgz':
                raise RuntimeError('unexpected Web preview package name/version')
            for path in consumer.rglob('*'):
                if path.is_file():
                    source = package_root / path.relative_to(consumer)
                    if not source.is_file() or sha256(source) != sha256(path):
                        raise RuntimeError(f'npm Web preview contains an unexpected or changed file: {path.name}')
        required = [*JS_REQUIRED, 'manifest.json']
        required += [path.relative_to(package_root).as_posix()
                     for path in (package_root / 'licenses').rglob('*') if path.is_file()]
        for name in required:
            if not (consumer / name).is_file() or sha256(package_root / name) != sha256(consumer / name):
                raise RuntimeError(f'npm SDK package omitted or changed {name}')
        application = packed / 'application'
        application.mkdir()
        (application / 'package.json').write_text(
            '{"name":"axiom-external-type-consumer","private":true,"type":"module"}\n',
            encoding='utf-8')
        install = [node, npm, 'install',
                   '--offline', '--ignore-scripts', '--no-audit', '--no-fund', packed / filename]
        print('COMMAND', json.dumps([str(arg) for arg in install]), flush=True)
        subprocess.run([str(arg) for arg in install], cwd=application, env=env, check=True)
        types = (verifier.parent / 'api_types_test.mts').read_text(encoding='utf-8')
        (application / 'consumer.mts').write_text(
            types.replace("'../../sdk/web/axiom.mjs'", "'@mostorm/axiom'"), encoding='utf-8')
        typecheck = [node, npm, 'exec',
                     '--yes', '--ignore-scripts', '--package', 'typescript@5.9.3', '--',
                     'tsc', '--noEmit', '--strict', '--target', 'es2022', '--module',
                     'nodenext', '--moduleResolution', 'nodenext', 'consumer.mts']
        print('COMMAND', json.dumps([str(arg) for arg in typecheck]), flush=True)
        subprocess.run([str(arg) for arg in typecheck], cwd=application, env=env, check=True)
        run([node, verifier, consumer, chrome,evidence/'npm-browser.json'], env)
        run([node, verifier, consumer, chrome, evidence/'npm-startup-progress.json', 'startup-progress'], env)
        run([node, verifier, consumer, chrome, evidence/'npm-external-fonts.json', 'fonts'], env)
        run([node, verifier, consumer, chrome, evidence/'npm-managed-fonts.json', 'managed-fonts'], env)
        run([node, verifier, consumer, chrome, evidence/'npm-cpu-worker.json', 'cpu-worker'], env)
        run([node, verifier, consumer, chrome, evidence/'npm-pending-fence.json', 'pending-fence'], env)
        # Verify the actual Demo ZIP, without substituting any local UI or fonts.
        demo = root / 'unzipped-demo'
        with zipfile.ZipFile(demo_archive) as package:
            package.extractall(demo)
        run([node, verifier, demo, chrome, evidence/'demo-browser.json'], env)
        # Exercise the current persistent-background, image-export and identity
        # capabilities through the actual packed consumer, including its Demo.
        for feature in ('background', 'image_export', 'object_identity'):
            run([node, verifier.parent / ('verify_' + feature + '.mjs'), consumer,
                 chrome, evidence / ('npm-' + feature + '.json')], env)
        if preview_version is not None:
            npm_preview_dir.mkdir(parents=True)
            tarball = Path(shutil.copyfile(packed / filename, npm_preview_dir / filename))
            (evidence / 'npm-preview.json').write_text(json.dumps({
                'version': preview_version, 'sha256': sha256(tarball), 'filename': filename,
                'source_revision': revision,
            }, indent=2) + '\n', encoding='utf-8')



def check_windows_tests(xml, required):
    cases = xml.findall('.//testcase')
    if (len(cases) != 34 or len(required) != 34 or 'SDKWindowsPublicAdapter' not in required
            or {c.get('name') for c in cases} != required
            or any(c.get('status') not in ('run', 'passed')
                   or any(c.find(tag) is not None for tag in ('failure', 'error', 'skipped')) for c in cases)):
        raise RuntimeError('missing, skipped or failed required native consumer regression')
    print('Windows SDK CTest 34/34 including SDKWindowsPublicAdapter', flush=True)


def check_windows_consumers(build, assets, digests, dll, revision, version):
    for receipt in ('windows-external.json', 'windows-zip-external.json'):
        result = json.loads((build / receipt).read_text(encoding='utf-8'))
        info = result['build_identity']
        if (result['status'] != 'PASS' or result['dll_sha256'] != dll
                or info['sdkVersion'] != version or info['sourceRevision'] != revision or info['dirty'] is not False):
            raise RuntimeError('Windows consumer identity mismatch: ' + receipt)
    for archive, name in zip(assets, ('bin/axiom.dll', 'axiom.dll'), strict=True):
        with zipfile.ZipFile(archive) as package:
            if package.namelist().count(name) != 1:
                raise RuntimeError('Expected one Windows DLL')
            with package.open(name) as member:
                if hashlib.file_digest(member, 'sha256').hexdigest() != dll:
                    raise RuntimeError('Windows SDK or Demo DLL differs from tested install')
        if sha256(archive) != digests[archive.name]:
            raise RuntimeError('Windows archive changed during consumer checks')
    print('Verified installed and ZIP consumers, SDK and Demo DLL SHA256', dll, flush=True)
    (build / 'windows-consumers.json').write_text(json.dumps(dict(
        revision=revision, version=version, run=os.getenv('GITHUB_RUN_ID'), digests=digests)), encoding='utf-8')


def main(*, desktop_gate=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--platform', required=True, choices=['windows', 'web'])
    p.add_argument('--facts', required=True, type=Path)
    p.add_argument('--skia', required=True, type=Path)
    p.add_argument('--build', required=True, type=Path)
    p.add_argument('--output', required=True, type=Path)
    p.add_argument('--revision', required=True)
    p.add_argument('--emsdk', type=Path)
    p.add_argument('--chrome', type=Path)
    p.add_argument('--native-install', type=Path, help='Also install the Windows native component from this graph')
    p.add_argument('--npm-preview-dir', type=Path)

    args = p.parse_args()
    if args.native_install and (args.platform != 'windows' or args.native_install.exists() or desktop_gate is not None):
        p.error('--native-install requires a fresh Windows consumer directory')
    if args.npm_preview_dir is not None and args.platform != 'web':
        p.error('--npm-preview-dir requires --platform web')
    if not (unqualified_check(os.environ) and args.npm_preview_dir is None
            and args.revision == os.environ.get('GITHUB_SHA')):
        require_fresh_build(os.environ)
    repo = Path(__file__).resolve().parents[2]
    actual_revision = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD'], text=True).strip()
    dirty = subprocess.check_output(['git', '-C', str(repo), 'status', '--porcelain'], text=True).strip()
    if actual_revision != args.revision or dirty:
        raise RuntimeError('release artifacts require the exact requested revision and a clean source checkout')
    facts = json.loads(args.facts.read_text(encoding='utf-8'))
    env = os.environ.copy()
    env['AXIOM_DEMO_PYTHON'] = sys.executable
    env.update(facts['environment'])
    env['AXIOM_EXPECTED_REVISION'] = args.revision
    semantic = Path(facts['environment']['AXIOM_SEMANTIC_RUNTIME_ROOT']).resolve(strict=True)
    protoc = Path(facts['environment']['AXIOM_PROTOC']).resolve(strict=True)
    skia = args.skia.resolve(strict=True)
    build = args.build.resolve()
    env['AXIOM_VERIFICATION_OUTPUT_DIR'] = str(build/'evidence')
    prefix = build / ('preview-install-' + args.revision[:12])
    configure = ['cmake', '-S', repo, '-B', build, '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=' + ('ON' if args.platform == 'windows' else 'OFF'), '-DCANVAS_BUILD_POC01=OFF',
        '-DCANVAS_BUILD_SEMANTIC=ON', '-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON',
        '-DCANVAS_BUILD_RENDER=ON', '-DCANVAS_BUILD_RF01=ON',
        '-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON',
        '-DCANVAS_SKIA_SDK_VARIANT=release',
        '-DCANVAS_SKIA_SDK_ROOT=' + skia.as_posix(),
        '-DCanvasSkia_DIR=' + (skia / 'lib/cmake/CanvasSkia').as_posix(),
        *consumer_cmake_arguments(semantic, protoc)]
    if args.platform == 'windows':
        configure += ['-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded', '-DAXIOM_BUILD_WINDOWS_SDK=ON']
    else:
        if not args.emsdk or not args.chrome:
            p.error('Web requires --emsdk and --chrome')
        emsdk = args.emsdk.resolve(strict=True)
        env.update({'EMSDK': str(emsdk), 'EM_CONFIG': str(emsdk / '.emscripten'),
                    'EMSDK_PYTHON': sys.executable,
                    'EMSDK_NODE': str(emsdk_node(emsdk)[0])})
        env['PATH'] = str(emsdk / 'upstream/emscripten') + os.pathsep + env['PATH']
        configure += ['-DAXIOM_CPU_PENDING_ERASE=ON', '-DCMAKE_TOOLCHAIN_FILE=' + (emsdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake').as_posix(), '-DAXIOM_BUILD_JS_SDK=ON']
    if args.native_install:
        configure += ['-DAXIOM_BUILD_NATIVE_SDK=ON', '-DAXIOM_ENABLE_NEARHUB_IMPORT=ON',
                      '-DAXIOM_INSTALL_DEVELOPER_COMPONENTS=OFF']
    run(configure, env)
    if args.platform == 'windows':
        targets = ['axiom_sdk', 'axiom_sdk_public_resources_tests',
                   'axiom_sdk_public_document_identity_tests', 'axiom_sdk_public_document_operations_tests',
                   'axiom_sdk_public_document_snapshot_tests', 'axiom_fc08_section_codec_tests',
                   'axiom_sdk_public_operation_identity_tests', 'axiom_sdk_public_object_identity_tests',
                   'axiom_sdk_public_document_background_tests', 'axiom_sdk_public_image_export_tests',
                   'axiom_sdk_public_selection_input_tests',
                   'axiom_fc02_text_tests','axiom_fc03_image_facade_tests','axiom_fc05_connector_facade_tests',
                   'axiom_fc08_section_consumer_tests','axiom_selection_summary_tests','axiom_selection_input_integration_tests',
                   'axiom_minimal_windows_text_tool_entry_tests','axiom_minimal_windows_text_pipeline_tests',
                   'axiom_windows_public_adapter_tests','axiom_fc00x_runtime_composition_tests','axiom_fc00x_runtime_facade_tests',
                   'axiom_brush_batch_frame_retry_tests']
    else:
        targets = ['axiom_js_runtime']
    if args.native_install:
        # Distinct export surfaces, both named axiom.dll in different target directories.
        targets.append('axiom_native')
    run(['cmake', '--build', build, '--target', *targets, '--parallel', '6'], env)
    if args.platform == 'windows':
        required = {'SDKPublicDocumentSnapshot','SDKPublicDocumentOperations','SDKPublicDocumentIdentity','SDKPublicResources',
                    'SDKPublicOperationIdentity','SDKPublicObjectIdentity','SDKPublicObjectIdentityProcessIsolation',
                    'SDKPublicDocumentBackground','SDKPublicImageExport','SDKPublicSelectionInput',
                    'FC02Text','FC03ImageFacade','FC05ConnectorFacade','FC08SectionConsumer','SelectionBatch3Summary',
                    'FC01ASelectionInputIntegration','FC02WindowsTextToolEntry','FC02WindowsTextToolFocus',
                    'FC02WindowsTextToolTouchFocus','FC02WindowsTextToolAfterInk','FC02WindowsTextFormatControls',
                    'FC02WindowsTextIngress','SDKWindowsPublicAdapter','FC00XRuntimeComposition','FC00XRuntimeFacade',
                    'FC00XBrushBatchEvaluation','FC00XBrushPressureCapability','FC00XBrushBatchSemantics',
                    'FC00XCanonicalBusyPreviewProgress','FC00XPreviewBusyCanonicalProgress','FC00XBusyCanonicalPendingFeedback',
                    'FC00XFatalProviderFailure','FC00XCancelKeepsViewport','FC00XFitFullScene'}
        if desktop_gate is not None:
            # Trusted service builds once. A limited desktop verifies the same install and ZIPs.
            return desktop_gate(required, build, args.output, args.revision, env)
        run(['ctest', '--test-dir', build, '-R','^('+'|'.join(sorted(required))+')$',
             '--no-tests=error', '--output-on-failure','--output-junit',build/'sdk-consumer-regressions.xml'], env)
        check_windows_tests(ET.parse(build/'sdk-consumer-regressions.xml').getroot(), required)
        run([build / 'runtime/semantic/tests/axiom_fc08_section_codec_tests.exe'], env)
        run(['cmake', '--install', build, '--component', 'AxiomSDK', '--prefix', prefix], env)
        if args.native_install:
            from tools.release.build_native_sdk import finish_install
            run(['cmake', '--install', build, '--component', 'AxiomNative', '--prefix', args.native_install.resolve()], env)
            finish_install('windows-x64', args.native_install.resolve(), True, False)
        font_assets = build / 'external-font-assets'
        stage_external_fonts(repo, font_assets)
        dll = sha256(prefix / 'bin/axiom.dll')
        demo = build / ('dll-demo-' + args.revision[:12])
        run([sys.executable, '-X', 'utf8', repo / 'verification/sdk_windows_dll/run_external.py', '--prefix', prefix,
             '--output', build / 'windows-external.json', '--export-dir', demo, '--font-assets', font_assets], env)
    else:
        run([emsdk_node(emsdk)[0], repo / 'verification/sdk_js/api_test.mjs'], env)
        run([emsdk_node(emsdk)[0], repo / 'verification/sdk_js/startup_progress_unit_test.mjs'], env)
        run([emsdk_node(emsdk)[0], '--test', repo / 'verification/sdk_js/pointer_input_test.mjs',
             repo / 'verification/sdk_js/chrome_shutdown_test.mjs'], env)
        run([emsdk_node(emsdk)[0], repo / 'verification/sdk_js/verify_browser.mjs', build / 'sdk/web', args.chrome,build/'js-browser.json'], env)
        run(['cmake', '--install', build, '--prefix', prefix], env)
        demo = prefix / 'js'
    assets = build_consumer_assets(args.platform, prefix, demo, repo, args.output, args.revision)
    if args.platform == 'web':
        verify_js_bundle(assets[0], assets[1], env, emsdk, args.chrome, args.revision, args.npm_preview_dir)
    else:
        digests = {asset.name: sha256(asset) for asset in assets}
        with tempfile.TemporaryDirectory(prefix='axiom-dll-zip-') as temp:
            with zipfile.ZipFile(assets[0]) as archive:
                archive.extractall(temp)
            run([sys.executable, '-X', 'utf8', repo / 'verification/sdk_windows_dll/run_external.py', '--prefix', temp,
                 '--output', build / 'windows-zip-external.json', '--font-assets', font_assets], env)
        check_windows_consumers(build, assets, digests, dll, args.revision, read_identity(repo)['displayVersion'])


if __name__ == '__main__':
    main()
