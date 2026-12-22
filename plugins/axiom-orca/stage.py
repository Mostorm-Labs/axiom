#!/usr/bin/env python3
"""Stage this plugin with one matching locally built Web SDK."""
import argparse
import shutil
from pathlib import Path

p = argparse.ArgumentParser()
p.add_argument('--web-sdk', required=True, type=Path)
p.add_argument('--output', required=True, type=Path)
args = p.parse_args()
source = Path(__file__).resolve().parent
for name in ('axiom.mjs', 'axiom.wasm', 'internal/axiom.mjs'):
    if not (args.web_sdk / name).is_file():
        p.error(f'matching Web SDK is missing {name}')
if args.output.exists():
    p.error('output must not already exist')
args.output.mkdir(parents=True)
shutil.copy(source / 'orca-plugin.json', args.output)
shutil.copytree(source / 'templates', args.output / 'templates')
(args.output / 'editor').mkdir()
for name in ('main.ts', 'sync.ts'):
    shutil.copy(source / 'editor' / name, args.output / 'editor' / name)
shutil.copytree(args.web_sdk, args.output / 'editor' / 'sdk',
                ignore=shutil.ignore_patterns('CMakeFiles', 'cmake_install.cmake'))
print(args.output)
