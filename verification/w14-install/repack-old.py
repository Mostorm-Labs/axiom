#!/usr/bin/env python3
"""Reproduce the local old-source W5 repack using the checked-in W14 packer.

This is a verification helper, not a published old package or release tool.
The old checkout remains untouched and the generated adapter is ephemeral.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

OLD_REVISION = 'e9c8bfa4af681ff7f34978ee4f5573715bd18e85'
CURRENT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--old-source', type=Path, required=True)
    parser.add_argument('--dependencies', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--windows-adapter', action='store_true',
                        help='Windows compatibility drill only, never an unmodified historical host')
    args = parser.parse_args()
    old = args.old_source.resolve(strict=True)
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=old, text=True).strip()
    status = subprocess.check_output(['git', 'status', '--porcelain', '--untracked-files=all'], cwd=old, text=True)
    if revision != OLD_REVISION or status:
        raise ValueError('old source must be clean and at the exact historical revision')
    packer = CURRENT / 'tools/release/headless_package.py'
    verifier = CURRENT / 'tools/release/headless_verify.py'
    expected = {
        packer: '7e583748604930aca3e6ddde246df0ee5f935df394b6e180c6e4e9702de90ffd',
        verifier: '5ff0892303d1c22a181e469db8befc917c0a3efb9b771a215dc6c721aefd44cf',
    }
    if any(hashlib.sha256(path.read_bytes()).hexdigest() != digest for path, digest in expected.items()):
        raise ValueError('W14 packer or verifier changed; inspect before reproducing')
    source = packer.read_text()
    substitutions = [
        ('import json\n', 'import json\nimport os\n'),
        ('ROOT = Path(__file__).resolve().parents[2]', 'ROOT = Path(os.environ["AXIOM_W14_OLD_ROOT"]).resolve()'),
        ("shutil.copyfile(ROOT / 'tools/release/headless_verify.py', root / 'bin/verify.py')",
         "shutil.copyfile(Path(os.environ[\"AXIOM_W14_CURRENT_ROOT\"]) / 'tools/release/headless_verify.py', root / 'bin/verify.py')"),
        ("shutil.copyfile(ROOT / 'tools/release/headless-local.md', root / 'README.md')",
         "shutil.copyfile(ROOT / 'packages/axiom-mcp/headless/README.md', root / 'README.md')"),
        ("'version':'0.1.0', 'private':True", "'version':'0.0.0', 'private':True"),
    ]
    for before, after in substitutions:
        if source.count(before) != 1:
            raise ValueError('checked-in packer changed; inspect before reproducing')
        source = source.replace(before, after, 1)
    environment = {**os.environ, 'AXIOM_W14_OLD_ROOT': str(old), 'AXIOM_W14_CURRENT_ROOT': str(CURRENT)}
    extra = []
    if args.windows_adapter:
        if os.name != 'nt' or subprocess.check_output(['git', 'status', '--porcelain'], cwd=CURRENT):
            raise ValueError('expected a clean Windows adapter checkout')
        adapter = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=CURRENT, text=True).strip()
        extra = ['--platform', 'windows-x64']
    with tempfile.TemporaryDirectory(prefix='axiom-w14-old-packer-') as temporary:
        script = Path(temporary) / 'stage.py'
        script.write_text(source)
        subprocess.run([sys.executable, str(script), '--dependencies', str(args.dependencies.resolve(strict=True)),
                        '--output', str(args.output.absolute()), *extra], env=environment, check=True)
    if args.windows_adapter:
        # Replace only private OS plumbing. Retain the historical owner, agent,
        # application logic, SDK facade, worker protocol and project codec.
        manifest = args.output / 'HEADLESS-MANIFEST.json'
        data = json.loads(manifest.read_bytes())
        paths = ['sdk/native/node/' + name for name in (
            'host-path.mjs', 'controller.mjs', 'project-files.mjs',
            'worker.py', 'project-files.py', 'windows_store.py')]
        paths.append('packages/axiom-mcp/src/windows_files.py')
        for path in paths:
            target = args.output / path
            target.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(CURRENT / path, target)
            data['files'][path] = hashlib.sha256(target.read_bytes()).hexdigest()
        if (subprocess.check_output(['git', 'status', '--porcelain'], cwd=CURRENT)
                or subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=CURRENT, text=True).strip() != adapter):
            raise ValueError('Windows adapter changed during staging')
        data['windows_adapter_revision'] = adapter
        manifest.write_text(json.dumps(data, indent=2) + '\n')
        print('Compatibility drill with Windows adapter ' + adapter)


if __name__ == '__main__':
    main()
