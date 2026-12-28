"""Prepare a private, ad hoc signed consumer copy of the verified macOS SDK."""
import hashlib
import json
import os
from pathlib import Path
import shutil

from tools.release.build_native_sdk import sign_macos_development_framework


def prepare(out, env):
    evidence = json.loads((out / 'ci-native-evidence-macos-arm64.json').read_text())
    source = out / 'ci-native-install-macos-arm64'
    consumer = out / 'headless-sdk'
    expected = dict(format='axiom-ci-native-verification-v1', target='macos-arm64',
                    source_revision=env['GITHUB_SHA'], run_id=env['GITHUB_RUN_ID'],
                    run_attempt=env['GITHUB_RUN_ATTEMPT'], qualification='NOT_QUALIFIED')
    if any(evidence.get(k) != value for k, value in expected.items()):
        raise ValueError('Wrong native verification identity')

    # A link back via ../ci-native-install-... would resolve inside the source
    # before the copy, but could let codesign modify the original afterwards.
    if source.is_symlink() or not (source / 'lib/axiom.framework/axiom').is_file():
        raise ValueError('Missing native framework')
    for path in source.rglob('*'):
        if path.is_symlink():
            link = path.readlink()
            if link.is_absolute() or '..' in link.parts or not path.resolve(strict=True).is_relative_to(source.resolve()):
                raise ValueError('Unsafe native framework link')
    shutil.copytree(source, consumer, symlinks=True)
    files = {p.relative_to(consumer).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in consumer.rglob('*') if p.is_file()}
    if not files or files != evidence['files']:
        raise ValueError('Native SDK differs from verification evidence')
    sign_macos_development_framework(consumer)
    return f"{expected['run_id']}:{expected['source_revision']}:{expected['run_attempt']}"


if __name__ == '__main__':
    from tools.ci.mac_schedule import seal
    proof = prepare(Path('out'), os.environ)
    with open(os.environ['GITHUB_OUTPUT'], 'a') as output:
        print('proof=' + proof, file=output)
        print('seal=' + seal(Path('out/headless-sdk')), file=output)
