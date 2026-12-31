"""Use only the reviewed manifest reader with the immutable Build 265 tools."""
import os
from pathlib import Path
import runpy
import subprocess
import sys

SOURCE = '0b169919cd9ddde4dbbc771ebbcd2e6267995b35'
ENTRIES = {'resume':'recover_release', 'notify-recovery':'publication_notice',
           'notify-only':'notification_recovery', 'originals':'delivery_probe'}


def start():
    control = Path(__file__).resolve().parent
    product = Path.cwd()
    env = os.environ
    entry = ENTRIES[env['GITHUB_JOB']]
    workflow = 'sdk-delivery-probe' if entry == 'delivery_probe' else 'release-recovery'

    def git(root, *args):
        return subprocess.check_output(['git', '--no-replace-objects', *args], cwd=root,
                                       env={'PATH':env['PATH']})

    if (env['GITHUB_EVENT_NAME'] != 'workflow_dispatch' or env['GITHUB_REF'] != 'refs/heads/main'
            or env['GITHUB_REF_PROTECTED'] != 'true' or env['GITHUB_REPOSITORY_ID'] != '1306396623'
            or env['GITHUB_WORKFLOW_REF'] != f'Mostorm-Labs/axiom/.github/workflows/{workflow}.yml@refs/heads/main'
            or env['GITHUB_SHA'] != env['GITHUB_WORKFLOW_SHA']
            or git(control, 'rev-parse', 'HEAD').decode().strip() != env['GITHUB_SHA']
            or git(product, 'rev-parse', 'HEAD').decode().strip() != SOURCE
            or git(control, 'show', 'HEAD:tools/release/github_read.py') != (control/'github_read.py').read_bytes()):
        raise SystemExit('Unexpected Build 265 checkout')

    # Keep all other imports, Git checks and package inputs on the original checkout.
    sys.path.insert(0, str(product))
    from tools import release
    original = release.__path__
    try:
        release.__path__ = [str(control)]
        from tools.release import github_read
    finally:
        release.__path__ = original
    if Path(github_read.__file__).resolve() != control/'github_read.py':
        raise SystemExit('Unexpected manifest reader')
    if entry == 'delivery_probe':
        sys.argv[1:] = ['originals']
        runpy.run_path(str(control/'delivery_probe.py'), run_name='__main__')
    else:
        runpy.run_module('tools.release.'+entry, run_name='__main__')


if __name__ == '__main__':
    start()
