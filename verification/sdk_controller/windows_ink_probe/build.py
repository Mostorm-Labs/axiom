"""Build a standalone Win32 ink probe against a verified native SDK install."""

import argparse
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from xml.etree import ElementTree

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT))
from tools.release.native_package import source_identity, validate_install
from tools.release.preview_package import copy_file, package_tree
from tools.release.version_identity import read_identity


def manifest_resource(version):
    # One RT_MANIFEST resource, including the null header required by MS .res.
    # This keeps cross builds independent of the Windows resource compiler.
    def resource(kind, index, data):
        header = struct.pack('<IIHHHHIHHII', len(data), 32, 0xffff, kind, 0xffff, index,
                             0, 0x30 if kind else 0, 0, 0, 0)
        return header + data + b'\0' * (-len(data) % 4)

    template = (HERE / 'app.manifest.in').read_text(encoding='utf-8')
    manifest = template.replace('@SDK_VERSION@', version).encode('utf-8')
    ElementTree.fromstring(manifest)
    return resource(0, 0, b'') + resource(24, 1, manifest)


def compile_probe(sdk, work, app, zig):
    source = HERE / 'main.cpp'
    includes = [sdk / 'include', ROOT / '.deps/nlohmann-json/single_include']
    defines = ['UNICODE', '_UNICODE', 'NOMINMAX', 'WIN32_LEAN_AND_MEAN', 'WINVER=0x0A00']
    libs = ['user32', 'gdi32', 'comctl32', 'comdlg32', 'ole32']
    inputs = [source, work / 'app.res', sdk / 'lib/axiom.lib']
    exe = app / 'AxiomInk.exe'
    if zig:
        zig = zig.resolve(strict=True)
        command = [zig, 'c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-Os', '-s',
                   '-Wall', '-Wextra', '-Werror', '-municode', '-Wl,--subsystem,windows',
                   *('-D' + flag for flag in defines), *('-I' + str(path) for path in includes),
                   *inputs, *('-l' + lib for lib in libs), '-o', exe]
        notices = app / 'licenses/toolchain'
        copy_file(zig.parent / 'LICENSE', notices / 'zig.txt')
        copy_file(zig.parent / 'lib/libc/mingw/COPYING', notices / 'mingw.txt')
        for name in ('libcxx', 'libcxxabi', 'libunwind'):
            copy_file(zig.parent / 'lib' / name / 'LICENSE.TXT', notices / (name + '.txt'))
    else:
        command = ['cl', '/nologo', '/std:c++20', '/O2', '/utf-8', '/MT', '/EHsc',
                   *('/D' + flag for flag in defines), *('/I' + str(path) for path in includes),
                   *inputs, *(lib + '.lib' for lib in libs), '/Fe:' + str(exe),
                   '/link', '/MACHINE:X64', '/SUBSYSTEM:WINDOWS', '/MANIFEST:NO']
    subprocess.run(command, cwd=work, check=True)


def build(install, output, zig=None):
    version = read_identity(ROOT)
    manifest = json.loads((install / 'native-manifest.json').read_text(encoding='utf-8'))
    revision = manifest['source_revision']
    if not re.fullmatch('[0-9a-f]{40}', revision):
        raise ValueError('Expected a full SDK source revision')
    sdk = validate_install(install, 'windows-x64', version['version'], revision)
    host_revision, host_dirty = source_identity(ROOT)
    with tempfile.TemporaryDirectory(prefix='axiom-ink-') as temp:
        work = Path(temp)
        stage = work / 'payload'
        app = stage / 'AxiomInk'
        app.mkdir(parents=True)
        (work / 'app.res').write_bytes(manifest_resource(version['displayVersion']))
        copy_file(sdk / 'bin/axiom.dll', app / 'axiom.dll')
        copy_file(sdk / 'assets/icudtl.dat', app / 'icudtl.dat')
        shutil.copytree(sdk / 'licenses', app / 'licenses')
        compile_probe(sdk, work, app, zig)

        # Track the probe and DLL independently when testing a prior SDK build.
        info = {'host_revision': host_revision, 'host_dirty': host_dirty,
                'sdk_revision': revision, 'sdk_version': manifest['sdk_version'],
                'sdk_dirty': manifest['dirty'], 'target': manifest['target']}
        (app / 'build-info.json').write_text(json.dumps(info, indent=2) + '\n', encoding='utf-8')
        usage = (HERE / 'README.md').read_text(encoding='utf-8').split('## 构建')[0].strip()
        (app / 'README.txt').write_text(usage + '\n', encoding='utf-8-sig', newline='\r\n')
        required = ['AxiomInk.exe', 'axiom.dll', 'icudtl.dat', 'build-info.json', 'README.txt']
        package_tree(stage, output, ['AxiomInk/' + name for name in required], revision,
                     'windows-ink-probe', version['version'], version['buildNumber'])
    print(f'{output}  SDK {manifest["sdk_version"]}  {revision}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--install', required=True, type=Path, help='Windows x64 native install')
    parser.add_argument('--output', required=True, type=Path, help='New ZIP path')
    parser.add_argument('--zig', type=Path, help='Zig executable for cross-compilation, defaults to MSVC')
    args = parser.parse_args()
    build(args.install, args.output, args.zig)
