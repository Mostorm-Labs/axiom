"""One-shot, read-only rehearsal of the promoted 2.12.7 originals."""
from pathlib import Path
import os
import re
import sys
import tempfile
import zipfile

SHA = '0b169919cd9ddde4dbbc771ebbcd2e6267995b35'
CANDIDATE = 'v2.12.7-rc.7'
MANIFEST = 'ad554e7755d0b3688a226c5f0d52142961ab3658a5d865f5b83793e16e2f214a'


def stage(label):
    print('checking=' + label, flush=True)


def registry():
    # This job checks out only this file and the GET-only client from protected main.
    from tools.release import registry_preflight as client
    packages = {client.WEB: '2.12.7', client.PROTOCOL: '2.12.7'}

    def read(path):
        if path == '/-/whoami':
            stage('identity')
        elif re.fullmatch(r'/@mostorm%2faxiom(?:-protocol)?(?:/\d+\.\d+\.\d+)?', path):
            stage(('protocol' if '-protocol' in path else 'web') +
                  ('_version' if path.endswith('/2.12.7') else '_metadata'))
        else:
            raise ValueError()
        return client.get(path)

    states = client.check_auto(packages, read=read, namespaces='')
    for name, role in zip(packages, ('web', 'protocol')):
        stage(role + '_availability')
        if states[name + '@2.12.7'] != 'available':
            raise ValueError()


def archives(reader, folder):
    from tools.release import approved_artifact, candidate_refs, candidate_run, exchange, recovery_state
    from tools.release.candidate_run import require
    stage('formal_binding')
    value = candidate_refs.promoted(reader.api, 'v2.12.7', SHA)
    require((value.candidate, value.run, value.attempt, value.build, value.manifest_sha256)
            == (CANDIDATE, 52999720368, 1, 265, MANIFEST))

    def restore(item, context):
        role = context['role']
        require(role in ('web', 'windows', 'apple', 'metadata', 'protocol', 'npm'))
        archive = folder/(role+'.zip')
        stage(role+'_transfer')
        exchange.fetch(context, str(item['id'])+':'+item['digest'][7:], archive)
        stage(role+'_unpack')
        with zipfile.ZipFile(archive) as packet:
            approved_artifact.verify(packet, context, folder)
        stage('next_receipt')

    stage('candidate_evidence')
    candidate_run.inspect(reader.api, reader.artifact, CANDIDATE, SHA, promotion=value, verify_packet=restore)
    stage('release_availability')
    require(not any(r['tag_name'] == 'v2.12.7' for r in recovery_state.items(reader.api, 'releases')))


def consumers(folder):
    from tools.release import npm_publish, protocol_package, web_first
    stage('web_source')
    source = folder/'source'
    package = npm_publish.prepare_package(folder/'axiom-sdk-js.zip', source, SHA)
    if (package['version'], package['buildNumber']) != ('2.12.7', 265):
        raise ValueError()
    stage('web_offline_install_and_import')
    web_first.consume(folder/'consumer', folder/'mostorm-axiom-2.12.7.tgz', source,
                      dict(version='2.12.7', build='265'))
    stage('protocol_source')
    if protocol_package.validate_archive(folder/'candidate.tgz', '52999720368', 265,
                                         '2.12.7', Path.cwd()) != ('2.12.7', 'latest'):
        raise ValueError()


def originals():
    from tools.release.github_read import GitHubRead
    if os.environ.get('NODE_AUTH_TOKEN'):
        raise ValueError()
    folder = None
    try:
        with tempfile.TemporaryDirectory(dir=os.environ['RUNNER_TEMP']) as tmp:
            folder = Path(tmp)
            archives(GitHubRead(os.environ['GH_TOKEN']), folder)
            del os.environ['GH_TOKEN']
            consumers(folder)
    finally:
        if folder is None:
            print('cleanup=not_created')
        elif os.path.lexists(folder):
            raise SystemExit('cleanup=failed')
        else:
            print('cleanup=ok')


if __name__ == '__main__':
    sys.path.insert(0, str(Path.cwd()))
    try:
        {'registry':registry, 'originals':originals}[sys.argv[1]]()
    except (Exception, SystemExit):
        sys.exit('probe=failed')
    print('probe=ok')
