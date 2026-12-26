"""Local Windows x64 Native and Scene checks. Keep every run in a fresh private directory."""
import argparse
import base64
import ctypes as ct
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import venv

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
W13 = HERE.parent / 'w13-native-mcp'
JSON_HEADER = ROOT / '.deps/nlohmann-json/single_include/nlohmann/json.hpp'


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def sha(path):
    with path.open('rb') as source:
        return hashlib.file_digest(source, 'sha256').hexdigest()


def load(path):
    return json.loads(path.read_bytes())


def inventory(folder):
    files = {}
    for child in folder.rglob('*'):
        require(not child.is_symlink() and not child.is_junction(), 'linked install entry')
        if child.is_file():
            files[child.relative_to(folder).as_posix()] = sha(child)
    return files


def amd64(path):
    with path.open('rb') as f:
        require(f.read(2) == b'MZ', 'missing DOS header')
        f.seek(60)
        f.seek(struct.unpack('<I', f.read(4))[0])
        require(f.read(6) == b'PE\0\0\x64\x86', 'expected an AMD64 binary')


def check_source(revision):
    def git(*args):
        return subprocess.check_output(['git', *args], cwd=ROOT).decode().strip()
    require(git('rev-parse', 'HEAD') == revision and not git('status', '--porcelain'), 'expected clean revision')


def sdk_identity(sdk, revision):
    sys.path.insert(0, str(ROOT))
    from tools.release.native_package import validate_install
    from tools.release.version_identity import read_identity
    version = read_identity(ROOT)
    manifest = load(sdk / 'native-manifest.json')
    require(manifest['qualification'] == 'NOT_QUALIFIED' and manifest['version'] == version['version'],
            'expected local development SDK')
    validate_install(sdk, 'windows-x64', version['version'], revision)
    require(inventory(sdk) == {**manifest['files'], 'native-manifest.json': sha(sdk / 'native-manifest.json')},
            'native inventory mismatch')
    amd64(sdk / 'bin/axiom.dll')
    return manifest


def dll_version():
    # Run in a separate interpreter with ICU beside the host executable.
    path = Path.cwd() / 'axiom.dll'
    dll = ct.CDLL(str(path))
    loaded = ct.create_unicode_buffer(32768)
    n = ct.windll.kernel32.GetModuleFileNameW(ct.c_void_p(dll._handle), loaded, len(loaded))
    require(0 < n < len(loaded) and Path(loaded.value) == path, 'unexpected ctypes DLL')
    text, ptr, size, handle = ct.c_char_p, ct.c_void_p, ct.c_size_t, ct.c_uint64
    dll.axiom_native_initialize.argtypes = [text, size]
    dll.axiom_native_create_headless.argtypes = [text, size, ptr, size, ct.c_uint32, ct.c_uint32, ptr]
    dll.axiom_native_call.argtypes = [text, text, size, ptr, size, ct.POINTER(handle)]
    dll.axiom_native_buffer_copy.argtypes = [handle, ptr, size, ct.POINTER(size)]
    dll.axiom_native_buffer_release.argtypes = [handle]
    dll.axiom_native_close.argtypes = [text]
    require(dll.axiom_native_initialize(None, 0) == 0, 'initialize failed')
    token = ct.create_string_buffer(33)
    options = b'{"permission":"localSingleUser"}'
    require(dll.axiom_native_create_headless(options, len(options), None, 0, 512, 512, token) == 0,
            'headless create failed')
    buf = handle()
    try:
        cmd = b'{"command":"version"}'
        require(dll.axiom_native_call(token, cmd, len(cmd), None, 0, ct.byref(buf)) == 0 and buf.value,
                'version call failed')
        length = size()
        require(dll.axiom_native_buffer_copy(buf, None, 0, ct.byref(length)) in (0, 5)
                and 0 < length.value <= 1024 * 1024, 'bad version size')
        data = ct.create_string_buffer(length.value)
        require(dll.axiom_native_buffer_copy(buf, data, length, ct.byref(length)) == 0, 'copy failed')
        return json.loads(data.raw)
    finally:
        released = not buf.value or dll.axiom_native_buffer_release(buf) == 0
        require(dll.axiom_native_close(token) == 0 and released, 'buffer release or session close failed')


def command(args, cwd, env=None, *, check=True):
    p = subprocess.run(list(map(str, args)), cwd=cwd, env=env, capture_output=True)
    if check and p.returncode:
        sys.stderr.buffer.write(p.stdout + p.stderr)
        raise RuntimeError(f'{Path(args[0]).name} exited {p.returncode}')
    return p


def build_cli(sdk, out, manifest):
    build, cli = out / 'build', out / 'cli'
    require(sha(JSON_HEADER) == 'aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63',
            'expected the locked 3.12.0 json.hpp Git blob (LF)')
    for args in (['-S', ROOT / 'tools/axiom-cli', '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                  f'-DAXIOM_NATIVE_SDK={sdk}', f'-DAXIOM_JSON_INCLUDE_DIR={JSON_HEADER.parents[1]}'],
                 ['--build', build, '--config', 'Release', '--parallel', '6'],
                 ['--install', build, '--config', 'Release', '--prefix', cli]):
        command(['cmake', *args], out)
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf8').splitlines()
    for key, path in [('AXIOM_NATIVE_LIBRARY:FILEPATH', sdk / 'lib/axiom.lib'),
                      ('AXIOM_NATIVE_INCLUDE:PATH', sdk / 'include'),
                      ('AXIOM_JSON_INCLUDE_DIR:PATH', JSON_HEADER.parents[1])]:
        require(f'{key}={path.as_posix()}' in cache, 'unexpected CLI dependency ' + key)
    installed = inventory(cli)
    files = manifest['files']
    expected = {name: digest for name, digest in files.items() if name.startswith('licenses/')}
    expected.update({'bin/axiom.exe': sha(build / 'axiom.exe'), 'bin/axiom.dll': files['bin/axiom.dll'],
                     'bin/icudtl.dat': files['assets/icudtl.dat']})
    require(installed == expected, 'CLI package differs from build and SDK')
    amd64(cli / 'bin/axiom.exe')
    for name in ('axiom.exe', 'axiom.dll'):
        imports = command(['dumpbin', '/dependents', cli / 'bin' / name], out).stdout
        (out / (name + '.imports')).write_bytes(imports)
        if name == 'axiom.exe':
            require(b'axiom.dll' in imports.lower(), 'Native CLI required')
    return installed


def check_consumers(sdk, out, env, manifest):
    consumer = out / 'consumer'
    consumer.mkdir()
    for name in ('axiom.dll', 'icudtl.dat'):
        source = out / 'cli/bin' / name
        require(sha(Path(shutil.copyfile(source, consumer / name))) == sha(source), 'consumer copy mismatch')
    for source in (HERE / 'windows-version.c', ROOT / 'verification/sdk_controller/native_headless_test.c'):
        command(['cl', '/nologo', '/O2', '/MT', '/utf-8', '/I' + str(sdk / 'include'), source,
                 '/link', sdk / 'lib/axiom.lib'], consumer)
    run = out / 'run'
    restricted = dict(env, PATH=os.pathsep.join([os.environ['SystemRoot'] + r'\System32', os.environ['SystemRoot']]))
    c = command([consumer / 'windows-version.exe', consumer / 'axiom.dll'], run, restricted)
    # Use the matching installed CPython runtime without changing its installation.
    host = consumer / 'python.exe'
    shutil.copyfile(Path(sys.base_prefix) / 'python.exe', host)
    pyenv = dict(restricted, PYTHONHOME=sys.base_prefix, PATH=restricted['PATH'] + os.pathsep + sys.base_prefix)
    py = command([host, '-B', '-s', '-S', Path(__file__).resolve(), '--read-dll'], consumer, pyenv)
    info = json.loads(c.stdout)
    require(info == json.loads(py.stdout), 'C and ctypes version replies differ')
    expected = {'ok': True, 'apiVersion': 1, 'platform': 'windows', 'sdkVersion': manifest['sdk_version'],
                'buildNumber': manifest['buildNumber'], 'sourceRevision': manifest['source_revision'], 'dirty': False}
    require(all(info.get(k) == v and type(info[k]) is type(v) for k, v in expected.items()), 'wrong DLL identity')
    smoke = command([consumer / 'native_headless_test.exe', run / 'headless.png'], run, restricted)
    (out / 'consumer.stderr').write_bytes(c.stderr + py.stderr + smoke.stderr)
    require(not (c.stderr + py.stderr + smoke.stderr), 'consumer diagnostics, inspect consumer.stderr')
    (out / 'version.json').write_bytes(c.stdout)
    return dict(expected, matchingCAndCtypes=True, loadedDllSha256=sha(consumer / 'axiom.dll'),
                headlessPngSha256=sha(run / 'headless.png'))


def install_mcp(out, source, mcp, sdk, locked, offline):
    """Consume the real release MCP tarball and a separate same-source Scene-only SDK tarball."""
    from tools.release.mcp_package import ARCHIVE, metadata, pack, verify
    packages, consumer = out / 'packs', out / 'npm'
    consumer.mkdir()
    env = {k: v for k, v in os.environ.items() if k.upper() not in ('NODE_AUTH_TOKEN', 'NPM_TOKEN')
           and not k.upper().startswith('NPM_CONFIG_')}
    env.update(npm_config_userconfig=str(out / 'user.npmrc'), npm_config_globalconfig=str(out / 'global.npmrc'),
               npm_config_registry='https://registry.npmjs.org/', npm_config_offline=str(offline).lower())
    pack(source, mcp, packages, env)
    archive = packages / ARCHIVE
    verify(archive, metadata(source), mcp)
    command(['npm.cmd', 'pack', '--ignore-scripts', '--pack-destination', packages], sdk, env)
    facade, = packages.glob('mostorm-axiom-*.tgz')
    runtime = {k: v for k, v in locked.items() if k and not v.get('dev') and not k.startswith('node_modules/@mostorm/')}
    entries, dependencies = dict(runtime), {}
    for tarball, directory in [(archive, mcp), (facade, sdk)]:
        meta = load(directory / 'package.json')
        spec = 'file:../packs/' + tarball.name
        dependencies[meta['name']] = spec
        integrity = base64.b64encode(hashlib.sha512(tarball.read_bytes()).digest()).decode('ascii')
        entry = {k: meta[k] for k in ('version', 'dependencies', 'engines', 'bin') if k in meta}
        entries['node_modules/' + meta['name']] = dict(entry, resolved=spec, integrity='sha512-' + integrity)
    package = dict(name='w14-scene-consumer', version='1.0.0', private=True, dependencies=dependencies, type='module')
    entries[''] = package
    (consumer / 'package.json').write_text(json.dumps(package))
    (consumer / 'package-lock.json').write_text(json.dumps(dict(lockfileVersion=3, requires=True, packages=entries)))
    command(['npm.cmd', 'ci', '--ignore-scripts', '--no-audit', '--no-fund'], consumer, env)
    modules = consumer / 'node_modules'
    installed = modules / '@mostorm/axiom-mcp'
    installed_sdk = modules / '@mostorm/axiom'
    for directory in (installed, installed_sdk):
        require(directory.resolve() == directory, 'linked consumer package')
    require(load(installed / 'package.json') == metadata(source)
            and inventory(installed / 'dist') == inventory(mcp / 'dist'), 'installed MCP differs from tested build')
    for file in ('axiom.mjs', 'api/axiom.mjs', 'api/internal/scene-json.mjs'):
        require(sha(installed_sdk / file) == sha(sdk / file), 'installed Scene facade differs')
    received = load(modules / '.package-lock.json')['packages']
    require(set(received) == set(entries) - {''}, 'installed dependency set changed')
    for name, expected in entries.items():
        if name:
            require(all(received[name][key] == expected[key] for key in ('version', 'integrity', 'resolved')),
                    'installed dependency mismatch ' + name)
    shutil.copyfile(source / 'test/installed.mjs', consumer / 'installed.mjs')
    shutil.copyfile(source / 'test/assets/login.axiom.json', consumer / 'login.axiom.json')
    shutil.copyfile(HERE / 'windows-files.mjs', consumer / 'windows-files.mjs')
    return dict(mcpSha256=sha(archive), sourceFacadeSha256=sha(facade), external=len(runtime))


def prepare_ts(out, offline):
    stage = out / 'ts'
    command([sys.executable, '-B', W13 / 'prepare-typescript.py', '--output', stage,
             *(['--offline'] if offline else [])], ROOT)
    mcp, sdk = stage / 'mcp', stage / 'source-sdk'
    source = ROOT / 'packages/axiom-mcp'
    locked = load(source / 'package-lock.json')['packages']
    actual = load(mcp / 'package-lock.json')['packages']
    external = set(locked) - {'', 'node_modules/@mostorm/axiom'}
    require(set(actual) == set(locked) | {'../source-sdk'}, 'dependency set changed')
    for key in external:
        require(all(actual[key][field] == locked[key][field] for field in ('version', 'resolved', 'integrity'))
                and load(mcp / key / 'package.json')['version'] == locked[key]['version'], 'lock drift ' + key)
    require((mcp / 'node_modules/@mostorm/axiom').resolve() == sdk and
            load(sdk / 'package.json')['version'] == load(ROOT / 'sdk/version.json')['version'],
            'wrong Web source facade')
    require(inventory(mcp / 'src') == inventory(source / 'src') and
            all(sha(mcp / 'dist' / f) == sha(source / 'src' / f) for f in ('files.py', 'windows_files.py')),
            'TS source/helper mismatch')
    installed = install_mcp(out, source, mcp, sdk, locked, offline)
    return dict(version=locked['']['version'], external=len(external),
                client=locked['node_modules/@modelcontextprotocol/sdk']['version'],
                installed=installed, windowsSha256=sha(mcp / 'dist/windows_files.py'),
                serverSha256=sha(mcp / 'dist/server.js'), helperSha256=sha(mcp / 'dist/files.py'),
                facadeSha256=sha(sdk / 'axiom.mjs'))


def runtime_environment(out):
    home, tmp = out / 'home', out / 'tmp'
    for p in (home, tmp, home / 'local', home / 'roaming'):
        p.mkdir(mode=0o700)
    venv.EnvBuilder(with_pip=False).create(out / 'python')
    scripts = out / 'python/Scripts'
    shutil.copyfile(scripts / 'python.exe', scripts / 'python3.exe')
    env = {key: os.environ[key] for key in ('SystemRoot', 'SystemDrive', 'COMSPEC', 'PATHEXT',
           'PROCESSOR_ARCHITECTURE', 'ProgramFiles') if key in os.environ}
    system = Path(os.environ['SystemRoot']) / 'System32'
    env.update(USERPROFILE=str(home), HOME=str(home), HOMEDRIVE=home.drive, HOMEPATH=str(home)[len(home.drive):],
               LOCALAPPDATA=str(home / 'local'), APPDATA=str(home / 'roaming'), TEMP=str(tmp), TMP=str(tmp),
               PATH=os.pathsep.join(map(str, [scripts, Path(shutil.which('node')).parent, system,
                                             system / 'WindowsPowerShell/v1.0'])))
    return env


def w5_preconditions(out, env):
    empty = out / 'run/w5-empty'
    empty.mkdir(mode=0o700)
    helper = ROOT / 'sdk/native/node/project-files.py'
    request = json.dumps({'op': 'identify', 'directory': str(empty)})
    probe = subprocess.run([out / 'python/Scripts/python3.exe', '-B', helper], env=env, cwd=empty,
                           input=request.encode(), capture_output=True)
    missing = [name for name in ('O_DIRECTORY', 'O_NOFOLLOW', 'O_NONBLOCK', 'getuid') if not hasattr(os, name)]
    fcntl = command([out / 'python/Scripts/python3.exe', '-B', '-c', 'import fcntl'], empty, env, check=False)
    if fcntl.returncode:
        missing.append('fcntl')
    for fn in (os.open, os.link, os.unlink):
        if fn not in os.supports_dir_fd:
            missing.append(fn.__name__ + '(dir_fd)')
    require(not any(empty.iterdir()), 'identify changed the directory')
    return dict(missing=missing, fcntlImportExit=fcntl.returncode, identifyExit=probe.returncode,
                identify=json.loads(probe.stdout), ready=not missing and probe.returncode == 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk', type=Path, required=True)
    parser.add_argument('--revision', required=True)
    parser.add_argument('--output', type=Path, required=True, help='new directory under a private scratch parent')
    parser.add_argument('--offline', action='store_true', help='require a prewarmed private npm cache')
    args = parser.parse_args()
    require(os.name == 'nt' and sys.version_info >= (3, 12) and ct.sizeof(ct.c_void_p) == 8,
            'use Windows x64 CPython 3.12+')
    check_source(args.revision)
    sdk = args.sdk.resolve(strict=True)
    manifest = sdk_identity(sdk, args.revision)
    out = args.output.absolute()
    require(out.resolve() == out and sdk not in out.parents, 'use a canonical output outside the SDK')
    out.mkdir(mode=0o700)
    run = out / 'run'
    run.mkdir(mode=0o700)
    info = dict(revision=args.revision, manifestSha256=sha(sdk / 'native-manifest.json'),
                sdkFiles=len(manifest['files']), qualification=manifest['qualification'])
    info['cli'] = build_cli(sdk, out, manifest)
    info['typescript'] = prepare_ts(out, args.offline)
    env = runtime_environment(out)
    info['consumers'] = check_consumers(sdk, out, env, manifest)
    info['w5'] = w5_preconditions(out, env)
    tests = command(['ctest', '--test-dir', out / 'build', '-C', 'Release', '--no-tests=error',
                     '--output-on-failure'], run, check=False)
    (out / 'ctest.log').write_bytes(tests.stdout + tests.stderr)
    info['ctestExit'] = tests.returncode
    fixture = run / 'scene.json'
    shutil.copyfile(ROOT / 'tools/axiom-cli/examples/scene.json', fixture)
    node = shutil.which('node')
    modules = out / 'npm/node_modules'
    client, cli = modules / '@modelcontextprotocol/sdk', out / 'cli/bin/axiom.exe'
    server = modules / '@mostorm/axiom-mcp/dist/server.js'
    python = out / 'python/Scripts/python.exe'
    w11 = HERE.parent / 'w11-contracts'
    checks = {
        'installed': ([node, out / 'npm/installed.mjs'], out / 'npm'),
        'file-boundaries': ([node, out / 'npm/windows-files.mjs'], out / 'npm'),
        'w11': ([python, '-B', w11 / 'compare.py', cli, server], run),
        'outcome': ([python, '-B', w11 / 'file_outcome_test.py', server.with_name('files.py')], run),
        'w13': ([node, W13 / 'compare.mjs', client, cli, server, fixture, run, '100'], run),
    }
    info['checks'] = {}
    for label, (cmd, cwd) in checks.items():
        p = command(cmd, cwd, env, check=False)
        (out / (label + '.stdout')).write_bytes(p.stdout)
        (out / (label + '.stderr')).write_bytes(p.stderr)
        info['checks'][label] = p.returncode
        print(label, p.returncode, flush=True)
    native = [W13 / 'native-probe.mjs', client, cli, fixture, run, '100']
    cases = ('native', 'ts-read', 'reopen')
    for case in cases:
        reference = (info.get('native', {}).get('result') or {}).get('faultFileSha256')
        extra = [reference] if case == 'reopen' and reference else []
        args_node = native if case == 'native' else [HERE / 'windows-mcp.mjs', case, *extra]
        p = command([node, *args_node], run, env, check=False)
        (out / (case + '.stdout')).write_bytes(p.stdout)
        (out / (case + '.stderr')).write_bytes(p.stderr)
        try:
            parsed = json.loads(p.stdout)
        except ValueError:
            parsed = None
        if case == 'native':
            valid = (parsed and parsed.get('rounds') == 100 and parsed.get('faultFileSha256')
                     and parsed.get('nativeSha256') == info['cli']['bin/axiom.exe']
                     and parsed.get('fixtureSha256') == sha(fixture))
        else:
            valid = parsed and parsed.get('passed') is True
        info[case] = dict(exit=p.returncode, passed=bool(p.returncode == 0 and valid), result=parsed)
        print(case, p.returncode, flush=True)
        (out / 'results.json').write_text(json.dumps(info, indent=2) + '\n', encoding='utf8')
    check_source(args.revision)
    passed = (info['w5']['ready'] and not tests.returncode and not any(info['checks'].values())
              and all(info[case]['passed'] for case in cases))
    return 0 if passed else 1


if __name__ == '__main__':
    if sys.argv[1:] == ['--read-dll']:
        print(json.dumps(dll_version()))
    else:
        sys.exit(main())
