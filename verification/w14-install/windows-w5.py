"""Check clean Windows W5 installs. An adapted historical drill cannot qualify original rollback."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OLD = 'e9c8bfa4af681ff7f34978ee4f5573715bd18e85'
sys.path.insert(0, str(ROOT))
from tools.release.headless_verify import verify
from tools.release.native_package import validate_install

checks = runpy.run_path(str(HERE / 'windows-verify.py'))
require, load, sha = checks['require'], checks['load'], checks['sha']


def verify_host(consumer, revision, version, adapter):
    package = 'node_modules/@mostorm/axiom-headless-local'
    host = consumer / package
    require(host.resolve() == host, 'linked host')
    files = verify(host, revision, version, 'windows-x64', adapter)
    lock = load(consumer / 'package-lock.json')['packages']
    actual = load(consumer / 'node_modules/.package-lock.json')['packages']
    require(set(actual) == set(lock) - {''} and all(
        lock[k][f] == v[f] for k, v in actual.items() for f in ('version', 'resolved', 'integrity')),
        'installed dependency set differs from the consumer lock')
    source = load(ROOT / 'packages/axiom-mcp/package-lock.json')['packages']
    runtime = {k:v for k, v in source.items() if k and not v.get('dev') and not k.startswith('node_modules/@mostorm/')}
    require(set(actual) == set(runtime) | {package} and all(
        actual[k][f] == v[f] for k, v in runtime.items() for f in ('version', 'resolved', 'integrity')),
        'unexpected external dependencies')
    spec = lock[package]['resolved']
    require(re.fullmatch(r'file:\.\./packs/[\w.-]+\.tgz', spec), 'expected sibling archive')
    archive = (consumer / spec[5:]).resolve(strict=True)
    require(archive.parent == consumer.parent / 'packs', 'unexpected pack location')
    integrity = 'sha512-' + base64.b64encode(hashlib.sha512(archive.read_bytes()).digest()).decode()
    require(lock[package]['integrity'] == integrity, 'package integrity mismatch')
    with tarfile.open(archive) as tar:
        require(tar.extractfile('package/HEADLESS-MANIFEST.json').read() ==
                (host / 'HEADLESS-MANIFEST.json').read_bytes(), 'installed manifest differs from tarball')
    for name in ('packages/axiom-mcp/src/windows_files.py', 'sdk/native/node/windows_store.py',
                 'sdk/native/node/worker.py', 'sdk/native/node/host-path.mjs', 'sdk/native/node/controller.mjs',
                 'sdk/native/node/project-files.py', 'sdk/native/node/project-files.mjs'):
        require(sha(host / name) == sha(ROOT / name), 'adapter differs from source ' + name)
    return host, dict(packageFiles=files, dependencies=len(runtime), archive=sha(archive),
                      manifest=sha(host / 'HEADLESS-MANIFEST.json'), lock=sha(consumer / 'package-lock.json'))


def prepare(sdk, consumer, out, node, revision, version, adapter=None):
    host, result = verify_host(consumer, revision, version + '.0', adapter)
    validate_install(sdk, 'windows-x64', version, revision)
    manifest = load(sdk / 'native-manifest.json')
    expected = {**manifest['files'], 'native-manifest.json':sha(sdk / 'native-manifest.json')}
    require(checks['inventory'](sdk) == expected and manifest['dirty'] is False
            and manifest['qualification'] == 'NOT_QUALIFIED', 'unexpected SDK identity')
    checks['amd64'](sdk / 'bin/axiom.dll')
    local = out / ('historical' if adapter else 'current')
    shutil.copytree(sdk, local)
    runtime = out / (local.name + '-python')
    runtime.mkdir(mode=0o700)
    exe = runtime / 'python3.exe'
    shutil.copyfile(Path(sys.base_prefix) / 'python.exe', exe)
    shutil.copyfile(local / 'assets/icudtl.dat', runtime / 'icudtl.dat')
    require(checks['inventory'](local) == expected and sha(runtime / 'icudtl.dat') == expected['assets/icudtl.dat'],
            'local SDK or ICU changed')
    system = Path(os.environ['SystemRoot']) / 'System32'
    env = {k:os.environ[k] for k in ('SystemRoot','SystemDrive','COMSPEC','PATHEXT','PROCESSOR_ARCHITECTURE',
                                    'ProgramFiles') if k in os.environ}
    home = str(out / 'home')
    env.update(USERPROFILE=home, HOME=home, TMP=home, TEMP=home, APPDATA=home, LOCALAPPDATA=home,
               PATH=os.pathsep.join(map(str, [runtime, Path(sys.base_prefix), node.parent, system])))
    probe = checks['command']([exe, '-I', '-B', '-S', '-X', 'utf8', HERE / 'windows-verify.py', '--read-dll'],
                              local / 'bin', env)
    info = json.loads(probe.stdout)
    require(not probe.stderr and info['sourceRevision'] == revision and info['dirty'] is False
            and info['platform'] == 'windows' and info['apiVersion'] == 1 and info['sdkVersion'] == version + '.0',
            'wrong DLL identity')
    result.update(source=revision, adapter=adapter, sdk=info['sdkVersion'], sdkFiles=len(manifest['files']),
                  nativeManifest=expected['native-manifest.json'], dll=expected['bin/axiom.dll'],
                  icu=expected['assets/icudtl.dat'])
    return local, host, env, result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--revision', required=True, help='expected current host and SDK source revision')
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--consumer', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--old-sdk', type=Path)
    parser.add_argument('--old-consumer', type=Path)
    a = parser.parse_args()
    if os.name != 'nt' or sys.version_info < (3, 12, 10) or not re.fullmatch('[0-9a-f]{40}', a.revision):
        parser.error('expected Windows x64, CPython 3.12.10+ and a full source commit')
    if bool(a.old_consumer) != bool(a.old_sdk):
        parser.error('supply both historical inputs or neither')
    sources = [p.resolve(strict=True) for p in (a.sdk, a.consumer, a.old_sdk, a.old_consumer) if p]
    out = a.output.absolute()
    require(out.resolve() == out and not any(p in out.parents for p in sources), 'use a separate canonical output')
    out.mkdir(mode=0o700)
    (out / 'home').mkdir(mode=0o700)
    node = Path(shutil.which('node')).resolve(strict=True)
    sdk, host, env, current = prepare(*sources[:2], out, node, a.revision, '2.11.0')
    report = {'current':current, 'originalWindowsRollbackQualified':False, 'qualification':'NOT_QUALIFIED'}

    def run(name, argv, environment=env, capture=True):
        result = checks['command'](argv, out, environment, check=False)
        (out / (name + '.stdout')).write_bytes(result.stdout)
        (out / (name + '.stderr')).write_bytes(result.stderr)
        report[name] = {'exit':result.returncode}
        if capture and not result.returncode:
            report[name]['result'] = json.loads(result.stdout)
        (out / 'results.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
        print(name, result.returncode, flush=True)
        require(not result.returncode, name + ' failed. Inspect preserved output. Do not retry a write.')

    run('store', [sys.executable, '-I', '-B', '-S', '-X', 'utf8', HERE / 'windows-store-test.py',
                  host, out / 'store-tests'], capture=False)
    run('owner', [node, '--test', HERE.parent / 'w5-headless/owner.test.mjs'],
        dict(env, AXIOM_W5_NATIVE_SDK=str(sdk), AXIOM_W5_INSTALLED_ROOT=str(host)), capture=False)
    run('project', [node, HERE / 'installed.mjs', sources[1], sdk, out / 'project'])
    if a.old_consumer:
        old, _, old_env, report['adaptedHistorical'] = prepare(*sources[2:], out, node, OLD, '2.10.0', a.revision)
        fixture = out / 'old.axiom'
        run('fixture', [node, HERE / 'create-old-fixture.mjs', sources[3], old, fixture], old_env)
        run('compatibility', [node, HERE / 'upgrade-rollback.mjs', sources[3], old, sources[1], sdk,
                              fixture, out / 'compatibility', '1234567890abcdef1234567890abcdef', 'none'])
        resource = HERE.parent / 'w6-project/fixtures/axis-web.axiom'
        require(sha(resource) == '65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b',
                'unexpected W6 fixture')
        run('resource', [node, HERE / 'upgrade-rollback.mjs', sources[3], old, sources[1], sdk,
                         resource, out / 'resource'])
    print('W5 installed checks only. Original Windows rollback remains unqualified.')


if __name__ == '__main__':
    main()
