"""W5 producer receipt -> standalone Native C ABI editor -> new installed W5 host."""
import argparse
import hashlib
from importlib.util import module_from_spec, spec_from_file_location
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
LIMIT = 32 * 1024 * 1024


def sha(file):
    with file.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--revision', required=True)
    p.add_argument('--consumer', type=Path, required=True, help='verified current W5 npm consumer')
    p.add_argument('--scene', type=Path, required=True, help='same-source Windows Scene check output')
    p.add_argument('--proof', type=Path, required=True, help='completed windows-w5.py result with resource phase')
    p.add_argument('--output', type=Path, required=True, help='new directory under a private scratch root')
    a = p.parse_args()
    require(sys.platform == 'win32' and sys.version_info >= (3, 12, 10) and re.fullmatch('[0-9a-f]{40}', a.revision),
            'expected Windows x64 CPython and a full pinned source revision')
    proof, consumer, scene = (path.resolve(strict=True) for path in (a.proof, a.consumer, a.scene))
    out = a.output.absolute()
    require(out.resolve() == out and not any(parent in out.parents for parent in (proof, consumer, scene)),
            'use a separate canonical output directory')
    receipt = json.loads((proof / 'results.json').read_bytes())
    current = receipt['current']
    sdk = proof / 'current'
    host = consumer / 'node_modules/@mostorm/axiom-headless-local'
    library = sdk / 'bin/axiom.dll'
    report = proof / 'resource.stdout'
    require(current['source'] == a.revision and current['adapter'] is None and current['sdk'] == '2.11.0.0'
            and current['nativeManifest'] == sha(sdk / 'native-manifest.json')
            and current['manifest'] == sha(host / 'HEADLESS-MANIFEST.json')
            and all(receipt[key]['exit'] == 0 for key in ('store', 'owner', 'project', 'compatibility', 'resource'))
            and receipt['resource']['result'] == json.loads(report.read_bytes()), 'producer identity or receipt')
    for folder, manifest in ((sdk, 'native-manifest.json'), (host, 'HEADLESS-MANIFEST.json')):
        metadata = json.loads((folder / manifest).read_bytes())
        require(metadata['source_revision'] == a.revision and metadata['dirty'] is False
                and metadata['platform' if folder == host else 'target'] == 'windows-x64'
                and all(sha(folder / name) == digest for name, digest in metadata['files'].items()),
                'unverified installed payload')
    shared = scene / 'npm/node_modules/@mostorm/axiom-mcp/dist/windows_files.py'
    info = json.loads((scene / 'results.json').read_bytes())
    require(info['revision'] == a.revision and sha(shared) == info['typescript']['windowsSha256']
            == sha(host / 'packages/axiom-mcp/src/windows_files.py'), 'file primitive identity')
    out.mkdir(mode=0o700)
    app = out / 'client'
    for directory in (app, app / 'projects', app / 'home', app / 'tmp'):
        directory.mkdir(mode=0o700)
    for item in ('native-client-driver.c', 'native-client.py', 'windows-native-client.py'):
        shutil.copyfile(HERE / item, app / item)
    for item in ('verify-fresh-input.mjs', 'native-client-reopen.mjs', 'windows-host.mjs'):
        shutil.copyfile(HERE / item, out / item)
    for file in (library, sdk / 'assets/icudtl.dat', shared):
        require(sha(Path(shutil.copyfile(file, app / file.name))) == sha(file), 'staging mismatch')
    node = Path(shutil.which('node')).resolve(strict=True)
    subprocess.run(['cl.exe', '/nologo', '/std:c11', '/O2', '/MT', '/utf-8', '/I' + str(sdk / 'include'),
                    'native-client-driver.c', '/Fedriver.exe', '/link', sdk / 'lib/axiom.lib'], cwd=app, check=True)
    imports = subprocess.check_output(['dumpbin.exe', '/dependents', 'driver.exe'], cwd=app)
    require(b'axiom.dll' in imports.lower(), 'Native DLL not linked')
    (out / 'driver.imports').write_bytes(imports)
    system = Path(os.environ['SystemRoot']) / 'System32'
    common = {k:os.environ[k] for k in ('SystemRoot','SystemDrive','COMSPEC','PATHEXT','PROCESSOR_ARCHITECTURE',
                                      'ProgramFiles') if k in os.environ}
    home = str(app / 'home')
    common.update(USERPROFILE=home, HOME=home, LOCALAPPDATA=home, APPDATA=home,
                  TMP=str(app / 'tmp'), TEMP=str(app / 'tmp'), PATH=str(system))
    hostenv = dict(common, PATH=os.pathsep.join(map(str, [proof / 'current-python', Path(sys.base_prefix),
                                                        node.parent, system])))
    require(sha(proof / 'current-python/icudtl.dat') == current['icu']
            and sha(proof / 'current-python/python3.exe') == sha(Path(sys.base_prefix) / 'python.exe'),
            'unexpected Python or ICU')

    def execute(label, command, directory, env):
        with (directory / (label + '.log')).open('xb') as stdout, (directory / (label + '.stderr')).open('xb') as stderr:
            result = subprocess.run(list(map(str, command)), cwd=directory, env=env, stdout=stdout, stderr=stderr)
        (out / (label + '.exit')).write_text(str(result.returncode))
        require(result.returncode == 0, label + ' failed. Inspect the retained files without replay.')
        return json.loads((directory / (label + '.log')).read_bytes())

    spec = spec_from_file_location('winio', app / 'windows_files.py')
    io = module_from_spec(spec)
    spec.loader.exec_module(io)
    producer = proof / 'resource'
    projects = producer / 'projects'
    original, fixture = projects / 'new.axiom', projects / 'source.axiom'
    input_file = app / 'projects/new.axiom'
    # The producing process has exited. Keep a read-only, non-shared handle
    # on its existing lock file. Never acquire a W5 lease or open a writer.
    with io.directory(dict(op='identify', directory=str(producer / 'store')), share=3) as (store, _), \
            io.relative(store, '.owner.lock', io.READ_DATA | io.READ_ATTRIBUTES, share=0) as lock, \
            io.directory(dict(op='identify', directory=str(projects)), share=3) as (source, _):
        io.state(lock)
        checkpoint = io.read_file(store, 'checkpoint.json', 64 * 1024 * 1024)
        require(json.loads(checkpoint)['status'] == 'clean', 'unresolved producer checkpoint')
        data = bytes(io.read_file(source, 'new.axiom', LIMIT))
        expected = receipt['resource']['result']['phases'][1]['outputSha256']
        require(hashlib.sha256(data).hexdigest() == expected, 'producer export changed')
        verified = execute('proof', [node, out / 'verify-fresh-input.mjs', consumer, sdk,
                                     fixture, original, report, a.revision], out, hostenv)
        require(verified['inputSha256'] == expected, 'input proof mismatch')
        # An exclusive copy in a new private directory gives the editor no
        # need for the producer's paths, grants, Node modules or checkpoint.
        with input_file.open('xb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        require(sha(input_file) == expected, 'copy mismatch')
        saved = execute('client-2', [sys.executable, '-I', '-B', '-S', '-X', 'utf8', app / 'windows-native-client.py',
                                     a.revision, expected], app, common)
        require(saved['originalSha256'] == expected and int(saved['revision']) == int(verified['revision']) + 1
                and saved['duplicateRejected'] and saved['build']['sourceRevision'] == a.revision,
                'unexpected editor result')
        reopened = execute('reopen', [node, out / 'native-client-reopen.mjs', consumer, sdk, app,
                                      out / 'proof.log'], out, hostenv)
        require(reopened['projectSha256'] == saved['projectSha256'] and reopened['pngSha256'] == saved['pngSha256']
                and io.read_file(source, 'new.axiom', LIMIT) == data and sha(input_file) == expected
                and io.read_file(store, 'checkpoint.json', 64 * 1024 * 1024) == checkpoint
                and sha(fixture) == verified['sourceSha256'], 'round trip changed a protected file')
    print(json.dumps(dict(revision=a.revision, driver=sha(app / 'driver.exe'), dll=sha(library),
                          document=verified['documentId'], before=verified['revision'], after=saved['revision'],
                          source=expected, output=saved['projectSha256'], png=saved['pngSha256'],
                          objects=len(reopened['objects']), resources=len(reopened['resources']),
                          originalPreserved=True, duplicateRejected=True, productUI=False)))


if __name__ == '__main__':
    main()
