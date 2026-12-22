#!/usr/bin/env python3
"""Type-check a root-import RN consumer against a disposable staged package."""
import argparse
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
from tools.release.demo_package import stage_react_native_sources

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--node-modules', type=Path, required=True,
                    help='Read-only local React Native and TypeScript dependencies')
parser.add_argument('--output', type=Path, required=True,
                    help='New disposable staging directory')
args = parser.parse_args()
source = args.node_modules.resolve(strict=True)
output = args.output.resolve()
if output.exists():
    parser.error('output must be a new directory')
modules = output / 'node_modules'
modules.mkdir(parents=True)
for item in source.iterdir():
    if item.name != '@mostorm':
        (modules / item.name).symlink_to(item.resolve(), target_is_directory=item.is_dir())
package = modules / '@mostorm' / 'axiom-react-native'
package.mkdir(parents=True)
stage_react_native_sources(REPO, package)
shutil.copy2(REPO / 'sdk/react-native/package.json', package / 'package.json')
shutil.copy2(REPO / 'verification/sdk_react_native_live/typed-consumer.mts', output / 'consumer.mts')
tsc = source / '.bin/tsc'
subprocess.run([str(tsc), '--noEmit', '--strict', '--skipLibCheck',
                '--module', 'ESNext', '--moduleResolution', 'Bundler',
                '--target', 'ES2022', '--lib', 'ES2022,DOM',
                str(output / 'consumer.mts')], check=True)
print('PASS: package-root RN import, async state, snapshot and restore types')
