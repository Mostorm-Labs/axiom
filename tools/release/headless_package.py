#!/usr/bin/env python3
"""Stage a local, explicit W5 host candidate; never publish it."""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dependencies', required=True, type=Path, help='isolated MCP node_modules including TypeScript')
    parser.add_argument('--output', required=True, type=Path, help='new staging directory')
    parser.add_argument('--platform', choices=('macos-arm64', 'windows-x64'), default='macos-arm64')
    parser.add_argument('--allow-dirty', action='store_true', help='create an explicitly dirty local test candidate')
    args = parser.parse_args()
    root = args.output.absolute()
    if root.exists() or root.is_symlink():
        parser.error('output must not already exist')
    dependencies = args.dependencies.resolve(strict=True)
    tsc = dependencies / 'typescript/bin/tsc'
    if not tsc.is_file():
        parser.error('isolated dependencies must include TypeScript')
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    status = subprocess.check_output(['git', 'status', '--porcelain'], cwd=ROOT, text=True)
    dirty = bool(status.strip())
    if dirty and not args.allow_dirty:
        parser.error('source tree is dirty; use --allow-dirty only for local testing')
    sdk = json.loads((ROOT / 'sdk/version.json').read_text())
    mcp = json.loads((ROOT / 'packages/axiom-mcp/package.json').read_text())
    expected_sdk = sdk['version'] + '.' + str(sdk['buildNumber'])
    facade = (ROOT / 'sdk/api/axiom.mjs').read_text(encoding='utf8')
    if not re.search(r"^export const SDK_VERSION = '" + re.escape(expected_sdk) + r"';$", facade, re.MULTILINE):
        raise ValueError('source facade and SDK version disagree')
    expected_deps = {name:mcp['dependencies'][name] for name in ('@modelcontextprotocol/sdk','zod','ws')}
    expected_deps['typescript'] = mcp['devDependencies']['typescript']
    expected_deps['@mostorm/axiom'] = sdk['version']
    for name, expected in expected_deps.items():
        actual = json.loads((dependencies / name / 'package.json').read_text())
        if actual.get('name') != name or actual.get('version') != expected:
            raise ValueError('unexpected build dependency: ' + name)
    paths = ['packages/axiom-mcp/headless', 'packages/axiom-live/index.mjs', 'sdk/native/node', 'sdk/api', 'sdk/web',
             'assets/fonts/noto-sans-cjk-sc', 'assets/fonts/imported/Xiaolai']
    if args.platform == 'windows-x64':
        paths.append('packages/axiom-mcp/src/windows_files.py')
    listed = subprocess.check_output(['git', 'ls-files', '-z', '--', *paths], cwd=ROOT).split(b'\0')
    root.mkdir(parents=True)
    try:
        # Compile the current source ourselves. A caller-provided dist could
        # otherwise be from another revision despite the manifest below.
        with tempfile.TemporaryDirectory(prefix='axiom-headless-build-', dir=root.parent) as temp:
            build = Path(temp)
            shutil.copytree(ROOT / 'packages/axiom-mcp/src', build / 'src')
            for name in ('package.json', 'tsconfig.json'):
                shutil.copyfile(ROOT / 'packages/axiom-mcp' / name, build / name)
            if args.platform == 'windows-x64':
                shutil.copytree(dependencies, build / 'node_modules')
            else:
                (build / 'node_modules').symlink_to(dependencies, target_is_directory=True)
            subprocess.run(['node', str(tsc), '--project', str(build)], cwd=build, check=True)
            shutil.copyfile(build / 'src/files.py', build / 'dist/files.py')
            dist = build / 'dist'
            dest = root / 'packages/axiom-mcp/dist'
            shutil.copytree(dist, dest)
        for entry in filter(None, listed):
            name = entry.decode('utf-8')
            source = ROOT / name
            if source.is_symlink() or not source.is_file():
                raise ValueError('unsupported source entry: ' + name)
            dest = root / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, dest)
        if (subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip() != revision
                or subprocess.check_output(['git', 'status', '--porcelain'], cwd=ROOT, text=True) != status):
            raise ValueError('source changed during staging')
        (root / 'bin').mkdir()
        (root / 'bin/axiom-headless.mjs').write_text("#!/usr/bin/env node\nimport '../packages/axiom-mcp/headless/service.mjs';\n", newline='\n')
        (root / 'bin/axiom-headless.mjs').chmod(0o755)
        shutil.copyfile(ROOT / 'tools/release/headless_verify.py', root / 'bin/verify.py')
        shutil.copyfile(ROOT / 'tools/release/headless-local.md', root / 'README.md')
        package = {'name':'@mostorm/axiom-headless-local', 'version':'0.1.0', 'private':True, 'type':'module',
                   'bin':{'axiom-headless':'bin/axiom-headless.mjs'}, 'exports':{}, 'engines':{'node':'>=22.14'},
                   'dependencies':{name:mcp['dependencies'][name] for name in ('@modelcontextprotocol/sdk','zod','ws')}}
        (root / 'package.json').write_text(json.dumps(package, indent=2)+'\n')
        files = {p.relative_to(root).as_posix():digest(p) for p in sorted(root.rglob('*')) if p.is_file()}
        identity = {'format':'axiom-headless-local-v1', 'source_revision':revision, 'dirty':dirty,
                    'sdk_version':expected_sdk, 'mcp_version':mcp['version'],
                    'platform':args.platform, 'qualification':'NOT_QUALIFIED', 'files':files}
        (root / 'HEADLESS-MANIFEST.json').write_text(json.dumps(identity, indent=2)+'\n')
    except BaseException:
        shutil.rmtree(root)
        raise
    print(json.dumps({'directory':str(root), **{k:v for k,v in identity.items() if k!='files'}}, indent=2))

if __name__ == '__main__':
    main()
