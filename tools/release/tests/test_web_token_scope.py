"""Synthetic Web commands verify the read token only reaches receipt admission."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class WebTokenScope(unittest.TestCase):
    def test_token_is_absent_from_build_and_present_only_for_receipt(self):
        root = Path(__file__).resolve().parents[3]
        script = (root/'.github/routing/web-pr.sh').read_text()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            chrome = path/'google-chrome'
            chrome.write_text('#!/bin/sh\nexit 0\n')
            chrome.chmod(0o700)
            log = path/'receipt'
            stub = r'''
source() { :; }
node() { test -z "${GH_TOKEN-}"; }
npx() { test -z "${GH_TOKEN-}"; }
python() {
  if [[ "$*" == '-c from tools.release.local_delivery import include_mcp; print(str(include_mcp()).lower())' ]]; then
    test -z "${GH_TOKEN-}" || return 1
    echo false
  elif [[ "$*" == '-m tools.release.local_delivery web' ]]; then
    test "${GH_TOKEN-}" = synthetic-read-token || return 1
    printf verified > "$TEST_RECEIPT"
  else
    test -z "${GH_TOKEN-}"
  fi
}
'''
            env = os.environ | dict(PATH=directory+os.pathsep+os.environ.get('PATH',''),
                GH_TOKEN='synthetic-read-token', AXIOM_AUTO_PRODUCER='true', RUNNER_OS='Linux',
                GITHUB_EVENT_NAME='push', GITHUB_SHA='a'*40, FULL_CI='true', INCLUDE_MCP='false',
                WEB_PREVIEW='false', TEST_RECEIPT=str(log))
            result = subprocess.run(['bash','-c',stub+script], cwd=root, env=env, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(log.read_text(), 'verified')
