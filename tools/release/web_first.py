"""Deliver Web once. Later writers must prove the same run's bytes, not just occupancy."""
import base64
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

from tools.release import exchange, local_delivery, registry_preflight as registry
from tools.release.npm_publish import prepare_package
from tools.release.preview_package import sha256
from tools.release.version_identity import read_identity

HOST = 'npm.nearhub.cc'
URL = 'https://' + HOST
ARCHIVE = 'axiom-sdk-js.zip'
WEB = registry.WEB
ROOT = Path(__file__).resolve().parents[2]


def require(ok, message):
    if not ok:
        raise ValueError(message)


def binding():
    e = os.environ
    build = read_identity(ROOT)
    receipt = json.loads(e['WEB_RECEIPT'])
    files = receipt['digests']
    from tools.release.candidate import contract
    context = exchange.binding('web', files)
    require(e['RUNNER_ENVIRONMENT'] == 'github-hosted' and e['RUNNER_OS'] == 'Linux'
            and e['RUNNER_ARCH'] == 'X64' and e['GITHUB_ACTOR'] == e['GITHUB_TRIGGERING_ACTOR'] == 'luckievan'
            and context['tag'] == 'refs/tags/v' + build['version']
            and str(build['buildNumber']) == context['build']
            and set(files) == local_delivery.delivery_roles()['web']
            and re.fullmatch('[a-f0-9]{64}', receipt['graphs']['web'])
            and receipt == dict(local_delivery.identity(), role='web', digests=files,
                                contract=contract('web'), graphs={'web': receipt['graphs']['web']})
            and re.fullmatch('[1-9][0-9]*:[0-9a-f]{64}', e['WEB_PACKET']), 'Unexpected Web producer')
    return dict(context, packet=e['WEB_PACKET'], package=WEB, version=build['version'], distTag='latest')


def restore(context, directory):
    directory.mkdir(mode=0o700)
    exchange.restore({'web': (context['digests'], context['packet'])}, directory)
    # The token-bearing step only needs the Web ZIP.
    for name in context['digests'].keys() - {ARCHIVE}:
        (directory / name).unlink()


def preflight(context, reuse):
    packages = registry.coordinates()
    require(packages[WEB] == context['version'] and registry.PROTOCOL in packages, 'Wrong package set')
    states = registry.check(packages, os.environ['FIRST_PUBLISH'], registry.get)
    web = states.pop(WEB + '@' + context['version'])
    require((web in ('occupied', 'available') if reuse is None else web == ('occupied' if reuse else 'available')) and len(states) == len(packages) - 1
            and all(s in ('first creation', 'available') for s in states.values()),
            'Conflicting or unverifiable release coordinates')
    return web


def digest(path):
    with path.open('rb') as stream:
        return 'sha512-' + base64.b64encode(hashlib.file_digest(stream, 'sha512').digest()).decode()


def download(context, integrity, dest, size):
    version = context['version']
    path = '/@mostorm%2faxiom'
    status, package = registry.get(path)
    code, exact = registry.get(path + '/' + version)
    require(status == code == 200 and package['name'] == WEB
            and package['dist-tags']['latest'] == version and (context.get('candidate') is True
                or registry.CONTROL in package['versions']),
            'Unexpected Web dist-tag or registry response')
    tar = f'/{WEB}/-/axiom-{version}.tgz'
    for entry in [package['versions'][version], exact]:
        require(entry['name'] == WEB and entry['version'] == version
                and entry['buildNumber'] == int(context['build'])
                and entry['dist']['integrity'] == integrity and entry['dist']['tarball'] == URL + tar,
                'Web metadata does not match this release')
    connection = http.client.HTTPSConnection(HOST, timeout=90)
    try:
        connection.request('GET', tar, headers={'Authorization': 'Bearer ' + os.environ['NODE_AUTH_TOKEN'],
                                                 'Cache-Control': 'no-cache'})
        response = connection.getresponse()
        require(response.status == 200, 'Web tarball unavailable or redirected')
        with dest.open('xb') as out:
            while block := response.read(1024 * 1024):
                require(out.tell() + len(block) <= size, 'Oversized Web tarball')
                out.write(block)
    finally:
        connection.close()
    require(dest.stat().st_size == size and digest(dest) == integrity, 'Web tarball changed')


def command(folder, *args, publish=False):
    # No job tokens, npm config, checkout or Actions outputs in the consumer.
    env = dict(PATH=os.environ['PATH'], HOME=str(folder), NPM_CONFIG_LOGS_MAX='0')
    if publish:
        env['NODE_AUTH_TOKEN'] = os.environ['NODE_AUTH_TOKEN']
    subprocess.run(args, cwd=folder, env=env, check=True, timeout=300,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def consume(directory, tarball, source, context):
    directory.mkdir()
    (directory / 'package.json').write_text('{"private":true}')
    command(directory, 'npm', 'install', '--offline', '--ignore-scripts', '--no-audit', '--no-fund', tarball)
    installed = directory / 'node_modules' / WEB

    def files(root):
        return {p.relative_to(root): sha256(p) for p in root.rglob('*') if p.is_file()}

    require(files(installed) == files(source), 'Installed package differs from the Web ZIP')
    command(directory, 'node', '--input-type=module', '-e', """
import {SDK_VERSION, SDK_SEMVER, SDK_BUILD_NUMBER, createRuntime} from '@mostorm/axiom'
const [,version,build] = process.argv
if (SDK_VERSION !== version+'.'+build || SDK_SEMVER !== version ||
    SDK_BUILD_NUMBER !== Number(build) || typeof createRuntime !== 'function') process.exit(1)
""", context['version'], context['build'])


def deliver(context, archive, directory, *, write):
    """Use the exact immutable Web packet both before and after publishing."""
    require(sha256(archive) == context['digests'][ARCHIVE], 'Different Web archive')
    source = directory / 'source'
    identity = prepare_package(archive, source, context['sha'])
    require(identity['version'] == context['version'] and str(identity['buildNumber']) == context['build'],
            'Wrong Web version or Build')
    command(directory, 'npm', 'pack', './source', '--offline', '--ignore-scripts')
    tarball = directory / f"mostorm-axiom-{context['version']}.tgz"
    integrity = digest(tarball)
    payload = json.dumps(dict(context, integrity=integrity), sort_keys=True, separators=(',', ':'))
    receipt = hashlib.sha256(payload.encode()).hexdigest()
    if write:
        require(os.environ['GITHUB_JOB'] == 'publish-web-first' and not os.getenv('WEB_PROOF'),
                'Unexpected publication job')
        consume(directory / 'candidate', tarball, source, context)
        if preflight(context, None) == 'available':
            cli = Path(shutil.which('npm')).resolve()
            require(cli.name == 'npm-cli.js', 'Missing locked npm CLI')
            try:
                command(directory, 'node', ROOT / 'tools/release/web_put.cjs', cli, tarball, integrity, context['version'], publish=True)
            except (subprocess.SubprocessError, TimeoutError):
                # Lost PUT acknowledgement: reads only, never resend.
                preflight(context, True)
    else:
        require(os.environ['GITHUB_JOB'] == 'publish' and os.environ['WEB_PROOF'] == receipt,
                'Missing or mismatched same-run Web receipt')
        preflight(context, True)
    downloaded = directory / 'registry.tgz'
    # Only GETs may recover from a transport interruption. Never resend a PUT,
    # accept a changed object, or turn an authorization error into absence.
    for attempt in range(3):
        try:
            download(context, integrity, downloaded, tarball.stat().st_size)
            break
        except (TimeoutError, ConnectionError, http.client.IncompleteRead):
            if attempt == 2:
                raise
            downloaded.unlink(missing_ok=True)
            time.sleep(2 ** attempt)
    consume(directory / 'readback', downloaded, source, context)
    if write:
        with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
            print('proof=' + receipt, file=output)


def main(mode):
    context = binding()
    assets = Path('release-assets')
    if mode == 'restore':
        restore(context, assets)
        return
    require(mode in ('publish', 'verify'), 'Wrong Web operation')
    with tempfile.TemporaryDirectory() as tmp:
        deliver(context, assets / ARCHIVE, Path(tmp).resolve(), write=mode == 'publish')
    print('Verified Web latest, exact archive, registry integrity and installed consumer.')


if __name__ == '__main__':
    try:
        main(sys.argv[1])
    except Exception:
        sys.exit('Web delivery or same-run verification failed. Inspect registry state before recovery.')
