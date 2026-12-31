"""Seal a tested Web tarball once, then restore the same bytes for either scope."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile

from tools.release import (batch_manifest, candidate_binding, candidate_refs, exchange, github_read,
                           npm_publish, pagination, registry_preflight, web_first, web_formal)
from tools.release.candidate_run import require
from tools.release.version_identity import read_identity


def context(name, sha, run, build, attempt, digests):
    return dict(repository=1306396623, run=str(run), sha=sha, tag='refs/tags/'+name,
                attempt=attempt, build=str(build), role='npm', digests=digests)


def seal(e):
    name = e['GITHUB_REF_NAME']
    scope, version, _ = candidate_binding.parse_candidate(name)
    run, build, attempt = (int(e['GITHUB_'+k]) for k in ('RUN_ID','RUN_NUMBER','RUN_ATTEMPT'))
    require(e['GITHUB_EVENT_NAME'] == 'push' and e['GITHUB_REF'] == 'refs/tags/'+name and attempt == 1
            and e['GITHUB_REPOSITORY_ID'] == '1306396623' and e['RUNNER_ENVIRONMENT'] == 'github-hosted'
            and e['GITHUB_JOB'] == ('web' if scope == 'web' else 'build')
            and read_identity(Path.cwd())['displayVersion'] == version+'.'+str(build)
            and e['GITHUB_SHA'] == subprocess.check_output(['git','rev-parse','HEAD'],text=True).strip())
    sha = e['GITHUB_SHA']
    folder = web_formal.DIRECTORY
    if scope == 'full':
        folder.mkdir(mode=0o700, parents=True)
        source = folder/'source'
        sdk = npm_publish.prepare_package(Path('out/preview-assets')/web_first.ARCHIVE, source, sha)
        require(sdk['version'] == version and sdk['buildNumber'] == build)
        web_first.command(folder, 'npm', 'pack', './source', '--offline', '--ignore-scripts')
    filename = f'mostorm-axiom-{version}.tgz'
    archive = folder/filename
    require(archive.is_file() and not archive.is_symlink())
    digest = exchange.digest(archive)
    web_first.consume(folder/'sealed-consumer', archive, folder/'source', dict(version=version, build=str(build)))
    require(exchange.digest(archive) == digest)
    files = {filename:digest}
    output = Path(e['RUNNER_TEMP'])/('npm-'+str(run))
    output.mkdir(mode=0o700)
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        tmp = Path(tmp)
        (tmp/'binding.json').write_text(json.dumps(context(name,sha,run,build,attempt,files),sort_keys=True))
        with tarfile.open(tmp/'packet.tar','x') as packet:
            packet.add(tmp/'binding.json','binding.json')
            packet.add(archive,filename,recursive=False)
        exchange.transform(exchange.install(tmp), tmp/'packet.tar', output/'sealed.age', e['AXIOM_RECIPIENT'])
    if scope == 'web':
        record = dict(repository_id=1306396623,run=run,attempt=attempt,sha=sha,ref=e['GITHUB_REF'],
                      build=build,digests=files)
        (output/batch_manifest.NAME).write_text(json.dumps(record,sort_keys=True,separators=(',',':'))+'\n')
    print('::notice::Verified Web candidate SHA256 '+digest)


def restore(value, files, packet, root):
    filename = f'mostorm-axiom-{value.version}.tgz'
    require(set(files) == {filename} and re.fullmatch('[0-9a-f]{64}',files[filename]))
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        binary = exchange.install(tmp)
        exchange.verify_recipient(binary)
        exchange.restore_packet(context(value.candidate,value.sha,value.run,value.build,value.attempt,files),
                                packet,root,binary,tmp)
    return root/filename


def full_archive(identity, root, api):
    from tools.release import candidate_run, recovery_state
    value = candidate_refs.check_origin(identity,api)
    run = api('actions/runs/'+str(value.run))
    jobs = recovery_state.items(api, f'actions/runs/{value.run}/attempts/{value.attempt}/jobs','jobs')
    web = candidate_run.job_success(jobs,'sdk / Build and verify web',
        ['Seal original Web tarball','Retain encrypted Web tarball'],run)
    notes = pagination.collect(api, f"check-runs/{web['id']}/annotations?per_page=100",annotation=True)
    prefix = 'Verified Web candidate SHA256 '
    hashes = [n['message'][len(prefix):] for n in notes if n.get('message','').startswith(prefix)]
    require(len(hashes)==1)
    listing = recovery_state.items(api, f'actions/runs/{value.run}/artifacts','artifacts')
    meta = candidate_run.artifact(api,listing,f'axiom-{value.run}-{value.attempt}-npm',run)
    return restore(value,{f'mostorm-axiom-{value.version}.tgz':hashes[0]},
                   str(meta['id'])+':'+meta['digest'][7:],root)


def unpack_source(archive, source, value):
    source.mkdir(mode=0o700)
    with tarfile.open(archive,'r:gz') as package:
        for entry in package:
            parts = entry.name.split('/')
            require(entry.isfile() and len(parts)>1 and parts[0]=='package'
                    and not set(parts).intersection(('', '..', '.')) and '\\' not in entry.name)
            target = source.joinpath(*parts[1:])
            target.parent.mkdir(parents=True,exist_ok=True)
            with package.extractfile(entry) as data, target.open('xb') as stream:
                shutil.copyfileobj(data,stream)
    manifest = json.loads((source/'package.json').read_text())
    require(manifest['name'] == registry_preflight.WEB and manifest['version'] == value.version
            and manifest['buildNumber'] == value.build and not manifest.get('scripts'))


def publish_web(value, files, packet, directory, *, api):
    """Read an occupied coordinate back. Only an authenticated absence permits one PUT."""
    require(value.scope == 'web')
    tarball = restore(value,files,packet,directory)
    source = directory/'source'
    unpack_source(tarball,source,value)
    c = dict(version=value.version, build=str(value.build))
    integrity = web_first.digest(tarball)
    web_first.consume(directory/'consumer',tarball,source,c)
    require(exchange.digest(tarball)==files[tarball.name])
    require(candidate_refs.promoted(api,candidate_refs.public_name(value.candidate),value.sha)==value)
    package = registry_preflight.WEB
    state = registry_preflight.check_auto({package:value.version})[package+'@'+value.version]
    require(state in ('available','occupied'))
    if state == 'available':
        tags = web_formal.available(value.version)
        cli = Path(shutil.which('npm')).resolve()
        require(cli == (web_first.ROOT/'.deps/node/lib/node_modules/npm/bin/npm-cli.js').resolve(strict=True))
        try:
            web_first.command(directory,'node',web_first.ROOT/'tools/release/web_put.cjs',cli,tarball,
                              integrity,value.version,publish=True)
        except (subprocess.SubprocessError, TimeoutError):
            print('Unconfirmed PUT. Readback only.')
        status, metadata = registry_preflight.get('/@mostorm%2faxiom')
        require(status == 200 and metadata['dist-tags'] == dict(tags,latest=value.version))
    downloaded = directory/'readback.tgz'
    web_first.download(c,integrity,downloaded,tarball.stat().st_size)
    web_first.consume(directory/'readback',downloaded,source,c)


if __name__ == '__main__':
    seal(os.environ)
