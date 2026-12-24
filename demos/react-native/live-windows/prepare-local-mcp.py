#!/usr/bin/env python3
"""Stage the locked, Live-only MCP entries for the RNW Demo."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--offline', action='store_true')
    parser.add_argument('--bundle-node', action='store_true', help='Place the Windows Node executable next to the Live entry')
    args = parser.parse_args()
    output = args.output.resolve()
    source = Path(__file__).resolve().parents[3] / 'packages/axiom-mcp'
    (output / 'src').mkdir(parents=True, exist_ok=True)
    for name in ('package.json', 'package-lock.json'):
        manifest = json.loads((source / name).read_text(encoding='utf-8'))
        root = manifest['packages'][''] if name == 'package-lock.json' else manifest
        # The SDK package validates file-mode drafts. Live dispatch uses the
        # mounted RN Controller, so this development stage needs no Web SDK.
        root['dependencies'].pop('@mostorm/axiom')
        if name == 'package-lock.json':
            manifest['packages'].pop('node_modules/@mostorm/axiom')
        (output / name).write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    files = ('live-rpc.ts', 'live-stdio.ts')
    for name in files:
        shutil.copyfile(source / 'src' / name, output / 'src' / name)
    npm = shutil.which('npm.cmd') or shutil.which('npm') or 'npm'
    node = shutil.which('node') or 'node'
    if args.bundle_node and Path(node).suffix.lower() != '.exe':
        parser.error('--bundle-node requires a Windows Node executable on PATH')
    subprocess.run([npm, 'ci', '--ignore-scripts', '--no-audit', '--no-fund',
                    *(['--offline'] if args.offline else [])], cwd=output, check=True)
    subprocess.run([node, 'node_modules/typescript/bin/tsc', '--target', 'ES2022', '--module', 'nodenext',
                    '--strict', '--outDir', 'dist', *(f'src/{name}' for name in files)], cwd=output, check=True)
    (output / 'dist/rnw-stdio.mjs').write_text(
        "import {startLiveStdio} from './live-stdio.js';\n"
        'await startLiveStdio(process.argv.slice(2));\n', encoding='utf-8')
    shutil.copyfile(Path(__file__).with_name('local-mcp.mjs'), output / 'dist/rnw-http.mjs')
    for name in ('slow-draw.mjs', 'draw-landing.mjs'):
        shutil.copyfile(Path(__file__).with_name(name), output / 'dist' / name)
    shutil.copyfile(Path(__file__).with_name('prompt-stdio.mjs'), output / 'dist/rnw-prompt-stdio.mjs')
    if args.bundle_node:
        shutil.copy2(node, output / 'node.exe')


if __name__ == '__main__':
    main()
