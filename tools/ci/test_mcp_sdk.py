#!/usr/bin/env python3
"""Test MCP against the same-run, verified public Web SDK package."""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

from tools.release.web_package import validate_js_features
from tools.release.version_identity import read_identity, validate_manifest

ROOT = Path(__file__).resolve().parents[2]


def extract_verified(archive, revision, destination, *, root=None):
    expected = read_identity(ROOT if root is None else Path(root))
    with zipfile.ZipFile(archive) as z:
        entries = z.namelist()
        if len(entries) != len(set(entries)):
            raise ValueError('duplicate SDK archive entry')
        if any(PurePosixPath(n).is_absolute() or '..' in PurePosixPath(n).parts or '\\' in n for n in entries):
            raise ValueError('unsafe SDK archive path')
        manifest = json.loads(z.read('manifest.json'))
        if (manifest.get('source_revision') != revision or manifest.get('kind') != 'js-sdk'
                or validate_manifest(manifest) != expected):
            raise ValueError('SDK artifact revision, kind or version mismatch')
        files = manifest['files']
        if set(files) != set(entries) - {'manifest.json'}:
            raise ValueError('SDK artifact file list mismatch')
        for name, digest in files.items():
            if hashlib.sha256(z.read(name)).hexdigest() != digest:
                raise ValueError('SDK artifact digest mismatch: ' + name)
        metadata = json.loads(z.read('package.json'))
        if (metadata.get('name') != '@mostorm/axiom' or metadata.get('version') != expected['version']
                or metadata.get('buildNumber') != expected['buildNumber']):
            raise ValueError('SDK npm identity mismatch')
        validate_js_features(metadata, entries)
        z.extractall(destination)
    return metadata


def check_dependency(spec, locked, version):
    """Allow the independent MCP lock to stay at a compatible SDK patch."""
    from tools.release.version_identity import SEMVER
    dependency = locked['node_modules/@mostorm/axiom']['version']
    if (not re.fullmatch(SEMVER, dependency) or not re.fullmatch(SEMVER, version)
            or spec != '^' + dependency or locked['']['dependencies']['@mostorm/axiom'] != spec):
        raise ValueError('MCP dependency and lock disagree')
    minimum = tuple(map(int, dependency.split('.')))
    actual = tuple(map(int, version.split('.')))
    if (actual < minimum or actual[:2] != minimum[:2]
            or (minimum[:2] == (0, 0) and actual != minimum)):
        raise ValueError('MCP dependency must admit the checked SDK patch')


def install_sdk(temp, sdk, metadata, consumer):
    """Resolve only the Web dependency locally in a disposable MCP copy."""
    spec = json.loads((consumer / 'package.json').read_text())['dependencies']['@mostorm/axiom']
    locked = json.loads((consumer / 'package-lock.json').read_text())['packages']
    check_dependency(spec, locked, metadata['version'])
    env = os.environ.copy()
    for key in tuple(env):
        upper = key.upper()
        if (upper in ('NODE_AUTH_TOKEN', 'NPM_TOKEN', 'GH_TOKEN', 'GITHUB_TOKEN', 'READ_TOKEN',
                      'GITHUB_ENV', 'GITHUB_OUTPUT', 'GITHUB_PATH', 'GITHUB_STEP_SUMMARY',
                      'GITHUB_STATE', 'WECOM_ROBOTS_KEY', 'AXIOM_STORE_TOKEN', 'AXIOM_NPM_TOKEN',
                      'AXIOM_SEALED_IDENTITY')
                or upper.startswith(('NPM_CONFIG_', 'ACTIONS_RUNTIME_', 'ACTIONS_ID_TOKEN_',
                                     'ACTIONS_CACHE_', 'ACTIONS_RESULTS_', 'AXIOM_XFER_'))
                or upper.endswith(('_TOKEN', '_SECRET', '_IDENTITY'))):
            del env[key]
    env.update({'npm_config_userconfig': str(temp / 'user.npmrc'), 'npm_config_globalconfig': str(temp / 'global.npmrc'),
                'npm_config_registry': 'https://registry.npmjs.org/'})
    subprocess.run(['npm', 'pack', '--offline', '--ignore-scripts', '--pack-destination', str(temp)], cwd=sdk, env=env, check=True)
    tarballs = list(temp.glob('*.tgz'))
    if len(tarballs) != 1:
        raise ValueError('expected one SDK tarball')
    package_path = consumer / 'package.json'
    package = json.loads(package_path.read_text())
    package['dependencies']['@mostorm/axiom'] = 'file:' + str(tarballs[0])
    package_path.write_text(json.dumps(package, indent=2) + '\n')
    subprocess.run(['npm', 'install', '--package-lock-only', '--ignore-scripts', '--no-audit', '--no-fund'], cwd=consumer, env=env, check=True)
    subprocess.run(['npm', 'ci', '--ignore-scripts', '--no-audit', '--no-fund'], cwd=consumer, env=env, check=True)
    installed = json.loads((consumer / 'node_modules/@mostorm/axiom/package.json').read_text())
    if installed['name'] != metadata['name'] or installed['version'] != metadata['version'] or installed.get('buildNumber') != metadata['buildNumber']:
        raise ValueError('installed SDK identity mismatch')
    return env


def install_headless(archive, *, producer=None, root=None):
    from tools.ci.web_receipt import verify
    revision = os.environ['GITHUB_SHA']
    if not re.fullmatch(r'[0-9a-f]{40}', revision) or not re.fullmatch(r'[1-9][0-9]*', os.environ['GITHUB_RUN_ID']):
        raise ValueError('expected a full revision and run ID')
    verify(archive, os.environ['WEB_RECEIPT'], producer or os.environ['GITHUB_RUN_ID'],
           revision, int(os.environ['GITHUB_RUN_ATTEMPT']))
    resolved_root = ROOT if root is None else Path(root)
    source = resolved_root / 'packages/axiom-mcp'
    modules = source / 'node_modules'
    if modules.exists() or modules.is_symlink():
        raise ValueError('Expected a clean headless consumer')
    # Tests import dist/ from the checkout. Leave the tracked manifests and lock untouched.
    with tempfile.TemporaryDirectory(dir=source.parent) as directory:
        temp = Path(directory)
        sdk = temp / 'sdk'
        sdk.mkdir()
        metadata = extract_verified(archive, revision, sdk, root=resolved_root)
        consumer = temp / 'mcp'
        consumer.mkdir()
        for filename in ('package.json', 'package-lock.json'):
            shutil.copy2(source / filename, consumer / filename)
        install_sdk(temp, sdk, metadata, consumer)
        (consumer / 'node_modules').rename(modules)


def main(archive, revision, output=None):
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('expected full revision')
    source = ROOT / 'packages/axiom-mcp'
    with tempfile.TemporaryDirectory(prefix='axiom-mcp-ci-') as temporary:
        temp = Path(temporary)
        sdk = temp / 'sdk'
        sdk.mkdir()
        metadata = extract_verified(archive, revision, sdk)
        consumer = temp / 'mcp'
        shutil.copytree(source, consumer, ignore=shutil.ignore_patterns('node_modules', 'dist', '.npmrc'))
        # The gateway integration tests import the sibling Agent from the same
        # revision. Stage only that test dependency, outside the MCP package.
        agent = temp / 'axiom-live'
        agent.mkdir()
        shutil.copy2(ROOT / 'packages/axiom-live/index.mjs', agent / 'index.mjs')
        env = install_sdk(temp, sdk, metadata, consumer)
        subprocess.run(['npm', 'test'], cwd=consumer, env=env, check=True)
        subprocess.run(['npm', 'run', 'test:contract'], cwd=consumer, env=env, check=True)
        browser = ROOT / 'verification/web-commands/browser.test.mjs'
        if browser.is_file() and env.get('GITHUB_EVENT_NAME') == 'pull_request':
            chrome = shutil.which('google-chrome')
            if not chrome:
                raise RuntimeError('Web command verification requires Chrome')
            subprocess.run(['node', '--test', str(browser)], cwd=ROOT, check=True,
                           env=dict(env, AXIOM_W1_WEB_SDK=str(sdk), AXIOM_P0_CHROME=chrome))
        if output is not None:
            from tools.release.mcp_package import pack
            pack(source, consumer, output, env)


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--headless':
        install_headless(Path(sys.argv[2]))
        sys.exit(0)
    if len(sys.argv) not in (3, 4):
        raise SystemExit('usage: python -m tools.ci.test_mcp_sdk SDK.zip REVISION [OUTPUT]')
    main(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]) if len(sys.argv) == 4 else None)
