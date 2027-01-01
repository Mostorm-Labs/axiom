from pathlib import Path
from unittest import TestCase


class MacSandboxTests(TestCase):
    def test_reviewed_process_has_no_token_or_sibling_access(self):
        import os
        import shutil
        import subprocess
        import sys
        import tempfile

        if sys.platform != 'darwin':
            self.skipTest('macOS sandbox required')
        routing = Path(__file__).resolve().parents[2] / '.github/routing'
        with tempfile.TemporaryDirectory(dir='/private/tmp') as directory:
            root = Path(directory)
            tree = root / 'tree'
            tree.mkdir()
            shutil.copyfile(Path(__file__).with_name('mac-sandbox-fixture.sh'), root / 'pr-sandbox.sh')
            for name in ('pr-build.sb', 'apple-tools.sh'):
                shutil.copyfile(routing / name, root / name)
            (root / 'mock-key').write_text('canary')
            (root / 'pr-build.sh').write_text('''set -eu
test -z "${GH_TOKEN-}${GITHUB_ENV-}${SSH_AUTH_SOCK-}"
echo "$HOME" > home
touch "$TMPDIR/ok"
test "$(command -v git)" = "$HOME/bin/git"
git --version
mkdir "$HOME/role"
test -d "$(HOME="$HOME/role" xcrun --sdk macosx --show-sdk-path)"
if cat ../mock-key >/dev/null 2>&1 || touch ../escape 2>/dev/null; then exit 1; fi
''')
            env = dict(os.environ, AXIOM_MAIN_PYTHON=sys.executable, GH_TOKEN='mock', GITHUB_ENV='mock', SSH_AUTH_SOCK='mock')
            for key in ('GITHUB_ACTIONS GITHUB_EVENT_NAME GITHUB_WORKFLOW_REF GITHUB_RUN_ID '
                        'GITHUB_RUN_ATTEMPT RUNNER_NAME ROLE MERGE AXIOM_BUILD_NUMBER '
                        'AXIOM_APPLE_PHYSICAL_EXECUTION AXIOM_EVIDENCE_SOURCE_COMMIT').split():
                env[key] = 'test'
            subprocess.run(['/bin/bash', root / 'pr-sandbox.sh'], cwd=tree, env=env, check=True)
            self.assertFalse(Path((tree / 'home').read_text().strip()).exists())
            self.assertFalse((root / 'escape').exists())

    def test_headless_sandbox_allows_loopback_and_denies_chrome_and_launchservices(self):
        import os
        import shutil
        import subprocess
        import sys
        import tempfile

        if sys.platform != 'darwin':
            self.skipTest('macOS sandbox required')
        routing = Path(__file__).resolve().parents[2] / '.github/routing'
        sandbox_text = Path(__file__).with_name('mac-sandbox-fixture.sh').read_text()
        self.assertNotIn('Google Chrome.app', sandbox_text)
        self.assertIn('com.apple.coreservices.launchservicesd', (routing / 'pr-build.sb').read_text())
        with tempfile.TemporaryDirectory(dir='/private/tmp') as directory:
            root = Path(directory)
            tree = root / 'tree'
            tree.mkdir()
            web_stage = root / 'web99'
            web_stage.mkdir()
            (web_stage / 'w5-browser-in.json').write_text('{"format":"axiom-w5-browser-capture-v1"}')
            shutil.copyfile(Path(__file__).with_name('mac-sandbox-fixture.sh'), root / 'pr-sandbox.sh')
            for name in ('pr-build.sb', 'apple-tools.sh'):
                shutil.copyfile(routing / name, root / name)
            (root / 'pr-build.sh').write_text('''set -eu
test -f out/mcp-sdk/w5-browser-in.json
test "$W5_BROWSER_IN" = "1:sha256:a:b"
python3 - <<'PY'
import socket
s = socket.socket()
s.bind(('127.0.0.1', 0))
s.listen(1)
c = socket.create_connection(('127.0.0.1', s.getsockname()[1]), timeout=5)
a, _ = s.accept()
c.sendall(b'ok')
assert a.recv(2) == b'ok'
c.close(); a.close(); s.close()
PY
if [ -e "/Applications/Google Chrome.app/Contents/Info.plist" ]; then
  if cat "/Applications/Google Chrome.app/Contents/Info.plist" >/dev/null 2>&1; then exit 1; fi
fi
''')
            env = dict(os.environ, AXIOM_MAIN_PYTHON=sys.executable, GITHUB_WORKSPACE=str(root),
                       WEB_RECEIPT='1:merge:1:' + 'a' * 64, WEB_IDENTITY='2:' + 'b' * 64 + ':' + 'c' * 40,
                       W5_BROWSER_IN='1:sha256:a:b', BUNDLE_IDENTITY='{}')
            for key in ('GITHUB_ACTIONS GITHUB_EVENT_NAME GITHUB_WORKFLOW_REF GITHUB_RUN_ID '
                        'GITHUB_RUN_ATTEMPT RUNNER_NAME ROLE MERGE AXIOM_BUILD_NUMBER '
                        'AXIOM_APPLE_PHYSICAL_EXECUTION AXIOM_EVIDENCE_SOURCE_COMMIT').split():
                env[key] = '99' if key == 'GITHUB_RUN_ID' else ('bundle' if key == 'ROLE' else 'test')
            subprocess.run(['/bin/bash', root / 'pr-sandbox.sh'], cwd=tree, env=env, check=True)
