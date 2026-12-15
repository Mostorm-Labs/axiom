import contextlib
import http.client
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.release.wecom_release import main, release_message, send_message


ENV = {"GITHUB_REF_NAME": "v2.3.0", "GITHUB_RUN_NUMBER": "139", "GITHUB_RUN_ID": "49609648713"}
RELEASE = {
    "tagName": "v2.3.0",
    "name": "Axiom SDK 2.3.0.139",
    "url": "https://github.com/Mostorm-Labs/axiom/releases/tag/v2.3.0",
    "isDraft": False,
    "isPrerelease": False,
    "publishedAt": "2026-12-15T18:30:25Z",
}
MOCK_KEY = "mock-robot-key"


class WeComReleaseTest(unittest.TestCase):
    def test_message_identifies_github_release_and_links_to_npm_status(self):
        self.assertEqual(
            release_message(RELEASE, ENV),
            "**Axiom SDK 2.3.0.139 已发布到 GitHub**\n\n"
            "[GitHub 发布页](https://github.com/Mostorm-Labs/axiom/releases/tag/v2.3.0) · "
            "[npm 发布状态](https://github.com/Mostorm-Labs/axiom/actions/runs/49609648713)",
        )

    def test_rejects_release_that_does_not_match_this_build(self):
        for field, value in (
            ("tagName", "v2.3.1"),
            ("name", "Axiom SDK 2.3.0.140"),
            ("url", "https://github.com/other/repo/releases/tag/v2.3.0"),
            ("isDraft", True),
            ("isPrerelease", True),
            ("publishedAt", None),
        ):
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "does not match"):
                release_message({**RELEASE, field: value}, ENV)

    @patch("tools.release.wecom_release.http.client.HTTPSConnection")
    def test_sends_one_utf8_markdown_request_to_wecom(self, connect):
        connection = connect.return_value
        with io.BytesIO(b'{"errcode":0}') as response:
            response.status = 200
            connection.getresponse.return_value = response
            content = release_message(RELEASE, ENV)
            send_message(MOCK_KEY, content)

        connect.assert_called_once_with("qyapi.weixin.qq.com", timeout=20)
        connection.request.assert_called_once()
        method, path, body, headers = connection.request.call_args.args
        self.assertEqual(method, "POST")
        self.assertEqual(path, "/cgi-bin/webhook/send?key=mock-robot-key")
        self.assertEqual(headers, {"Content-Type": "application/json; charset=utf-8"})
        self.assertEqual(json.loads(body), {"msgtype": "markdown", "markdown": {"content": content}})
        self.assertIn("已发布".encode("utf-8"), body)
        connection.close.assert_called_once()

    @patch("tools.release.wecom_release.http.client.HTTPSConnection")
    def test_missing_key_diagnosed_without_a_send(self, connect):
        output, errors = io.StringIO(), io.StringIO()
        with tempfile.TemporaryDirectory() as directory:
            metadata = Path(directory) / "release.json"
            metadata.write_text(json.dumps(RELEASE), encoding="utf-8")
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                self.assertEqual(main(metadata, ENV), 1)
        connect.assert_not_called()
        self.assertEqual(output.getvalue(), "")
        self.assertIn("Missing WECOM_ROBOTS_KEY repository secret", errors.getvalue())

    @patch("tools.release.wecom_release.http.client.HTTPSConnection")
    def test_transport_failure_does_not_report_request_url_or_retry(self, connect):
        connection = connect.return_value
        connection.request.side_effect = http.client.HTTPException(f"failed send?key={MOCK_KEY}")
        with self.assertRaisesRegex(ValueError, "^WeCom webhook request or response failed$") as failure:
            send_message(MOCK_KEY, "fixture")
        self.assertNotIn(MOCK_KEY, str(failure.exception))
        self.assertIsNone(failure.exception.__cause__)
        connection.request.assert_called_once()

    @patch("tools.release.wecom_release.http.client.HTTPSConnection")
    def test_redirect_and_wecom_errors_are_not_success(self, connect):
        connection = connect.return_value
        for status, body, diagnostic in (
            (302, b"", "did not return HTTP 200"),
            (200, b'{"errcode":93000}', "errcode 93000"),
            (200, b'{"errcode":false}', "no integer errcode"),
            (200, b"not JSON", "request or response failed"),
        ):
            with self.subTest(status=status, body=body), io.BytesIO(body) as response:
                response.status = status
                connection.reset_mock()
                connection.getresponse.return_value = response
                with self.assertRaisesRegex(ValueError, diagnostic):
                    send_message(MOCK_KEY, "fixture")
                connection.request.assert_called_once()
