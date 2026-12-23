#!/usr/bin/env python3
"""Stage the isolated-frame SDK diagnostic into a new local folder."""
import argparse
import json
import shutil
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument('--web-sdk', type=Path, required=True)
parser.add_argument('--scene', type=Path, required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
if args.output.exists():
    parser.error('output must not already exist')
for name in ('axiom.mjs', 'axiom.wasm', 'internal/axiom.mjs'):
    if not (args.web_sdk / name).is_file():
        parser.error(f'missing matching SDK artifact: {name}')
editor = args.output / 'editor'
editor.mkdir(parents=True)
shutil.copytree(args.web_sdk, editor / 'sdk')
shutil.copyfile(Path(__file__).with_name('sdk-frame.mjs'), editor / 'main.ts')
shutil.copyfile(args.scene, editor / 'login.axiom.json')
(args.output / 'sample.axiom-frame-probe').write_text('diagnostic only\n')
manifest = {
    'manifestVersion': 2, 'id': 'axiom-sdk-frame-probe', 'name': 'Axiom SDK frame probe',
    'version': '0.1.0', 'description': 'Read-only Axiom SDK diagnostic.',
    'engines': {'orca': '>=1.4.248'}, 'execution': 'sandboxed-ui', 'pluginApi': 1,
    'contributes': {'customEditors': [{'id': 'probe', 'title': 'SDK frame probe',
        'extensions': ['.axiom-frame-probe'], 'entry': 'editor/main.ts', 'frame': 'isolated'}]},
}
(args.output / 'orca-plugin.json').write_text(json.dumps(manifest, indent=2) + '\n')
