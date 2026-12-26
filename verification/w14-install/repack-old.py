#!/usr/bin/env python3
"""Reproduce the local old-source W5 repack using the checked-in W14 packer.

This is a verification helper, not a published old package or release tool.
The old checkout remains untouched and the generated adapter is ephemeral.
"""
import argparse
import hashlib
import os
from pathlib import Path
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
    args = parser.parse_args()
    old = args.old_source.resolve(strict=True)
    revision = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=old, text=True).strip()
    status = subprocess.check_output(['git', 'status', '--porcelain', '--untracked-files=all'], cwd=old, text=True)
    if revision != OLD_REVISION or status:
        raise ValueError('old source must be clean and at the exact historical revision')
    packer = CURRENT / 'tools/release/headless_package.py'
    verifier = CURRENT / 'tools/release/headless_verify.py'
    expected = {
        packer: '5d75f0fe1ecfb16c068a958c02b61ef4dfb1df86c7df82cc6c1169d762326f31',
        verifier: '157775f8ae35265a476aa3ea069bc557c5704cba1f97efdeba0925517127268c',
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
    with tempfile.TemporaryDirectory(prefix='axiom-w14-old-packer-') as temporary:
        script = Path(temporary) / 'stage.py'
        script.write_text(source)
        subprocess.run([sys.executable, str(script), '--dependencies', str(args.dependencies.resolve(strict=True)),
                        '--output', str(args.output.absolute())], env=environment, check=True)


if __name__ == '__main__':
    main()
