import base64
import contextlib
import io
import json
import os
import subprocess
import unittest
from unittest.mock import call, patch

from tools.release import npm_preview_readback as readback


VERSION = "2.2.0-web.49695289612.1"
PACKAGE = "@mostorm/axiom"
SHASUM = "a" * 40
INTEGRITY = "sha512-" + base64.b64encode(bytes(64)).decode()
PACKAGE_METADATA = {
    "name": PACKAGE, "versions": ["2.2.0", VERSION],
    "dist-tags": {"latest": "2.2.0", "web-preview": VERSION},
}
EXACT_METADATA = {"name": PACKAGE, "version": VERSION, "dist.shasum": SHASUM, "dist.integrity": INTEGRITY}


@patch.dict(os.environ, {"NODE_AUTH_TOKEN": "mock-token", "PREVIEW_VERSION": VERSION}, clear=True)
@patch.object(readback, "npm_read")
class NpmPreviewReadbackTest(unittest.TestCase):
    def test_present_retains_both_digests_and_tags(self, npm):
        npm.side_effect = [b"mock-user", json.dumps(PACKAGE_METADATA), json.dumps(EXACT_METADATA)]
        self.assertEqual(readback.readback(VERSION), {
            "package": PACKAGE, "version": VERSION, "status": "present",
            "tags": PACKAGE_METADATA["dist-tags"], "dist": {"shasum": SHASUM, "integrity": INTEGRITY},
        })
        self.assertEqual(npm.call_args_list, [
            call("whoami"), call("view", PACKAGE, "name", "versions", "dist-tags", "--json"),
            call("view", f"{PACKAGE}@{VERSION}", "name", "version", "dist.shasum", "dist.integrity", "--json"),
        ])

    def test_absent_requires_valid_package_version_list(self, npm):
        npm.side_effect = [
            b"mock-user", json.dumps({"name": PACKAGE, "versions": ["2.2.0"], "dist-tags": {"latest": "2.2.0"}}),
        ]
        self.assertEqual(readback.readback(VERSION), {
            "package": PACKAGE, "version": VERSION, "status": "absent",
            "tags": {"latest": "2.2.0", "web-preview": None},
        })
        self.assertEqual(npm.call_count, 2)

    def test_errors_are_inconclusive_and_raw_output_is_suppressed(self, npm):
        for responses in (
            [subprocess.CalledProcessError(1, "npm", output=b"private auth details")],
            [b"mock-user", subprocess.TimeoutExpired("npm", 30)],
            [b"mock-user", subprocess.CalledProcessError(1, "npm", output=b'{"error":{"code":"E404"}}')],
            [b"mock-user", b'{"name":"@mostorm/axiom","versions":[],"dist-tags":{}}'],
            [b"mock-user", json.dumps(PACKAGE_METADATA), b'{"error":{"code":"E404"}}'],
            [b"mock-user", json.dumps(PACKAGE_METADATA), json.dumps({**EXACT_METADATA, "dist.shasum": "invalid"})],
        ):
            with self.subTest(responses=responses), contextlib.redirect_stdout(io.StringIO()) as output:
                npm.side_effect = responses
                self.assertEqual(readback.main(), 1)
                self.assertEqual(output.getvalue().split(":")[0], "Inconclusive")
                self.assertNotIn("private auth details", output.getvalue())

    def test_invalid_input_is_rejected_before_npm(self, npm):
        with self.assertRaises(ValueError):
            readback.readback(VERSION + "\n--registry=example.invalid")
        npm.assert_not_called()
