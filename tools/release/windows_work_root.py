"""Bounded, run-specific CI-01 release workspace."""
import hashlib
import os
from pathlib import Path
import re


def directory(env=None):
    e = os.environ if env is None else env
    run, attempt = e.get('GITHUB_RUN_ID', ''), e.get('GITHUB_RUN_ATTEMPT', '')
    if (e.get('RUNNER_NAME') != 'windows-ci-01' or e.get('GITHUB_JOB') != 'build-windows'
            or not re.fullmatch(r'[1-9][0-9]*', run) or not re.fullmatch(r'[1-9][0-9]*', attempt)):
        raise ValueError('Unexpected Windows workspace context')
    revision = e.get('GITHUB_SHA', '')
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('Unexpected Windows workspace revision')
    base = Path(e.get('ProgramData', ''))
    root = Path(e.get('AXIOM_WINDOWS_RUN_ROOT', ''))
    binding = f'1306396623/{run}/{attempt}/{revision}'
    identifier = hashlib.sha256(binding.encode('ascii')).hexdigest()[:32]
    if (not base.is_absolute() or '..' in base.parts or root != base / f'AxiomUI-{identifier}'
            or not root.is_absolute() or '..' in root.parts or not root.is_dir()):
        raise ValueError('Unexpected Windows workspace')
    if any(p.is_symlink() or p.is_junction() for p in (root, *root.parents)):
        raise ValueError('Unexpected Windows workspace redirection')
    return root
