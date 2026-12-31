"""Create and validate CI-01's private, per-run handoff directories."""
import os
from pathlib import Path
import subprocess

SCRIPT = Path(__file__).resolve().parents[2] / '.github/desktop/windows-private.ps1'


def ensure(path):
    path = Path(path)
    if not path.is_absolute() or '..' in path.parts:
        raise ValueError('Invalid Windows handoff directory')
    env = {key: os.environ[key] for key in ('SystemRoot', 'TEMP', 'TMP', 'LOCALAPPDATA', 'AXIOM_WINDOWS_RUN_ROOT',
                                             'GITHUB_JOB', 'GITHUB_RUN_ID', 'GITHUB_RUN_ATTEMPT', 'GITHUB_SHA', 'RUNNER_NAME', 'ProgramData') if key in os.environ}
    env['AXIOM_PRIVATE_DIRECTORY'] = str(path)
    shell = Path(os.environ['SystemRoot']) / 'System32/WindowsPowerShell/v1.0/powershell.exe'
    try:
        result = subprocess.run([shell, '-NoProfile', '-NonInteractive', '-Command', SCRIPT.read_text(encoding='utf-8')], env=env,
                                stdin=subprocess.DEVNULL, capture_output=True, timeout=45)
    except subprocess.TimeoutExpired:
        raise ValueError('Windows handoff directory check timed out') from None
    except (OSError, subprocess.SubprocessError):
        raise ValueError('Cannot secure Windows handoff directory') from None
    if result.returncode or path.is_symlink() or path.is_junction() or not path.is_dir():
        raise ValueError('Cannot secure Windows handoff directory')
