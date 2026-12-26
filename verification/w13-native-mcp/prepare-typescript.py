#!/usr/bin/env python3
"""Stage the same-source Web facade and locked TypeScript MCP dependencies."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--output', type=Path, required=True, help='new disposable directory')
p.add_argument('--offline', action='store_true', help='resolve npm dependencies only from cache')
a = p.parse_args()
out = a.output.resolve()
if out.exists():
    p.error('output must not already exist')
out.mkdir(parents=True)
sdk, mcp = out / 'source-sdk', out / 'mcp'
shutil.copytree(ROOT / 'sdk/web', sdk)
shutil.copytree(ROOT / 'sdk/api', sdk / 'api')
shutil.copytree(ROOT / 'packages/axiom-mcp', mcp,
                ignore=shutil.ignore_patterns('node_modules', 'dist', '.npmrc'))
for name in ('axiom.mjs', 'axiom.d.mts'):
    f = sdk / name
    f.write_text(f.read_text(encoding='utf8').replace("'../api/", "'./api/"), encoding='utf8')
f = sdk / 'internal/anchor-layer.mjs'
f.write_text(f.read_text(encoding='utf8').replace("'../../api/", "'../api/"), encoding='utf8')
f = mcp / 'package.json'
package = json.loads(f.read_text(encoding='utf8'))
package['dependencies']['@mostorm/axiom'] = 'file:../source-sdk'
f.write_text(json.dumps(package, indent=2) + '\n', encoding='utf8')
env = {k: v for k, v in os.environ.items() if k.upper() not in ('NODE_AUTH_TOKEN', 'NPM_TOKEN')
       and not k.upper().startswith('NPM_CONFIG_')}
env.update({'npm_config_userconfig': str(out / 'user.npmrc'),
            'npm_config_globalconfig': str(out / 'global.npmrc'),
            'npm_config_registry': 'https://registry.npmjs.org/'})
npm = 'npm.cmd' if os.name == 'nt' else 'npm'
flags = ['--ignore-scripts', '--no-audit', '--no-fund'] + (['--offline'] if a.offline else [])
subprocess.run([npm, 'install', '--package-lock-only', *flags], cwd=mcp, env=env, check=True)
subprocess.run([npm, 'ci', *flags], cwd=mcp, env=env, check=True)
# Avoid the package's POSIX `cp` script on Windows.
tsc = mcp / 'node_modules/typescript/bin/tsc'
subprocess.run(['node', str(tsc)], cwd=mcp, env=env, check=True)
shutil.copy2(mcp / 'src/files.py', mcp / 'dist/files.py')
print('MCP_SDK_ROOT=' + str(mcp / 'node_modules/@modelcontextprotocol/sdk'))
print('TS_SERVER=' + str(mcp / 'dist/server.js'))
print('This source-profile facade has no built WASM and qualifies only the Scene draft path.')
