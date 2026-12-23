"""Verify the standalone protocol package if it exists in the checked-out tree."""
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))


def run(*args):
    subprocess.run([str(arg) for arg in args], check=True)


def main():
    if not Path('sdk/protocol/package.json').exists():
        if 'AXIOM_PROTOCOL_BUILD_NUMBER' in os.environ:
            raise ValueError('Missing release protocol package')
        print('Protocol package absent in this revision')
        return
    run('npm', 'ci', '--ignore-scripts', '--prefix', 'sdk/protocol')
    run(sys.executable, '-m', 'unittest', 'tools.release.tests.test_protocol_package',
        'tools.release.tests.test_protocol_registry', 'tools.release.tests.test_protocol_run',
        'tools.release.tests.test_protocol_workflow', '-v')
    run(sys.executable, 'tools/setup_build_environment.py', '--semantic', '--facts-output', 'out/protocol-facts.json', '--status')
    run(sys.executable, 'tools/setup_build_environment.py', '--semantic', '--offline', '--status')
    from tools.semantic.cmake_consumer import consumer_cmake_arguments
    facts = json.loads(Path('out/protocol-facts.json').read_text())['environment']
    run('cmake', '-S', '.', '-B', 'out/protocol-native', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Debug',
        '-DBUILD_TESTING=OFF', '-DCANVAS_BUILD_SEMANTIC=ON', '-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON',
        '-DAXIOM_BUILD_PROTOCOL_FIXTURES=ON',
        *consumer_cmake_arguments(Path(facts['AXIOM_SEMANTIC_RUNTIME_ROOT']), Path(facts['AXIOM_PROTOC'])))
    run('cmake', '--build', 'out/protocol-native', '--target', 'axiom_parser_kinds_fixture', '--parallel', '4')
    fixture = Path('out/protocol-native/runtime/semantic/axiom_parser_kinds_fixture')
    run(fixture, 'out/protocol-fixtures')
    run('node', 'sdk/protocol/test.mjs', 'out/protocol-fixtures', 'sdk/protocol/descriptor.pb')
    run(fixture, 'verify_protocol', 'out/protocol-fixtures')
    for name in ('simulated-future.bin', 'simulated-future-oneof.bin'):
        run(fixture, 'reject_unknown', 'out/protocol-fixtures/' + name)
    output = Path(os.environ.get('AXIOM_PROTOCOL_CI_OUTPUT', 'out/protocol-candidate'))
    args = ['--build-number', os.environ.get('AXIOM_PROTOCOL_BUILD_NUMBER', '0')]
    if os.environ.get('PROTOCOL_WEB_PREVIEW') == 'true':
        version = json.loads(Path('sdk/version.json').read_text())['version']
        args.extend(['--npm-version', f"{version}-web.{os.environ['GITHUB_RUN_ID']}.1", '--tag', 'web-preview'])
    run(sys.executable, 'tools/release/protocol_package.py', 'pack', '--output', output, *args)
    archives = list(output.glob('*.tgz'))
    if len(archives) != 1:
        raise ValueError('Expected one protocol package')
    consumer = Path('out/protocol-consumer')
    consumer.mkdir(parents=True)
    run('npm', 'install', '--prefix', consumer, '--ignore-scripts', '--no-audit', '--no-fund', archives[0].resolve(), 'typescript@5.9.3')
    for name in ('test.mjs', 'typecheck.mts'):
        shutil.copy2(Path('sdk/protocol') / name, consumer / name)
    run('node', consumer / 'test.mjs', 'out/protocol-fixtures', Path('sdk/protocol/descriptor.pb').resolve())
    run(consumer / 'node_modules/.bin/tsc', '--noEmit', '--strict', '--module', 'nodenext', '--moduleResolution', 'nodenext', '--target', 'es2022', consumer / 'typecheck.mts')


if __name__ == '__main__':
    main()
