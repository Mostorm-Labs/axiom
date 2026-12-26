import contextlib
import hashlib
import http.client
import io
import json
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile
import unittest
from unittest.mock import patch

from tools.release import wecom_release as wecom


main, send_message = wecom.main, wecom.send_message
CURRENT, PREVIOUS = "8f61e8fee0e10d59ee020918ff368e05e3aa26ed", "b" * 40
RUN = "49609648713"
ENV = {
    "GITHUB_REF_NAME": "v2.3.0", "GITHUB_RUN_NUMBER": "139", "GITHUB_RUN_ID": RUN,
    "GITHUB_SHA": CURRENT, "CHANNEL": "full",
}
RELEASE = {
    "id": 42, "tag_name": "v2.3.0", "name": "Axiom SDK 2.3.0.139",
    "html_url": f"{wecom.REPO_URL}/releases/tag/v2.3.0",
    "draft": False, "prerelease": False, "published_at": "2026-12-15T18:30:25Z",
}
PREVIOUS_RELEASE = {
    **RELEASE, "id": 29, "tag_name": "v2.2.0", "name": "Axiom SDK 2.2.0.123",
    "published_at": "2026-12-13T08:29:14Z", "assets": [{"name": wecom.WEB_ASSET, "state": "uploaded"}],
}
RELEASE_MANIFEST = {
    "format": "axiom-consumer-release-v1", "source_revision": CURRENT,
    "version": "2.3.0", "buildNumber": 139, "sdk_version": "2.3.0.139",
    "assets": {wecom.WEB_ASSET: "c" * 64},
}
WEB_IDENTITY = {"version": f"2.3.0-web.{RUN}.1", "revision": CURRENT, "buildNumber": 139}
WEB_ENV = {**ENV, "CHANNEL": "web", "WEB_IDENTITY": json.dumps(WEB_IDENTITY), "WEB_BASELINE": "null"}
BUILD_AND_SOURCE = f"构建号 139 · 源码 [8f61e8fee0e1]({wecom.REPO_URL}/commit/{CURRENT})"
MOCK_KEY = "mock-robot-key"
COMPARE = f"{wecom.REPO_URL}/compare/{PREVIOUS}...{CURRENT}"
WORKFLOW = Path(__file__).resolve().parents[3] / ".github/workflows/sdk-execute.yml"


class WeComReleaseTest(unittest.TestCase):
    @patch.object(wecom, "commit_subjects", return_value=["Fix [toolbar](https://example.com) @all", "Update 墨迹"])
    @patch.object(wecom, "tag_revision", side_effect=[CURRENT, PREVIOUS])
    @patch.object(wecom, "gh_json", side_effect=[
        RELEASE, RELEASE_MANIFEST,
        [[{**RELEASE, "id": 57, "published_at": "2026-12-16T00:00:00Z"}, RELEASE,
          {**PREVIOUS_RELEASE, "prerelease": True}], [PREVIOUS_RELEASE]],
    ])
    def test_full_message_uses_previous_formal_release_on_later_page(self, gh, tag, commits):
        self.assertEqual(
            wecom.release_message(ENV),
            "**Axiom SDK 2.3.0.139 正式发布**\n\n"
            f"[GitHub 发布页]({RELEASE['html_url']}) · [发布记录]({wecom.REPO_URL}/actions/runs/{RUN})"
            f"\n{BUILD_AND_SOURCE}\n\n**本次更新（自 2.2.0.123）**\n[完整变更对比]({COMPARE})"
            "\n- Fix ［toolbar］（https：//example.com） ＠all\n- Update 墨迹",
        )
        self.assertEqual([call.args for call in tag.call_args_list], [("v2.3.0",), ("v2.2.0",)])
        self.assertIn("--paginate", gh.call_args.args)
        commits.assert_called_once_with(PREVIOUS, CURRENT)

    @patch.object(wecom, "tag_revision", return_value=CURRENT)
    def test_full_rejects_mismatched_release_or_revision(self, tag):
        for field, value in (
            ("tag_name", "v2.3.1"), ("name", "Axiom SDK 2.3.0.140"), ("draft", True),
            ("prerelease", True), ("published_at", None), ("html_url", "https://example.com/releases/v2.3.0"),
        ):
            with self.subTest(field=field), patch.object(wecom, "gh_json", side_effect=[{**RELEASE, field: value}, RELEASE_MANIFEST]):
                with self.assertRaisesRegex(ValueError, "does not match the published"):
                    wecom.release_message(ENV)
        tag.return_value = PREVIOUS
        with self.assertRaisesRegex(ValueError, "does not resolve"):
            wecom.release_message(ENV)

    @patch.object(wecom, "tag_revision", return_value=CURRENT)
    def test_full_requires_release_manifest_to_match_source_and_build(self, tag):
        for manifest, error in (
            ({**RELEASE_MANIFEST, "source_revision": PREVIOUS}, "tag, revision and SDK asset"),
            ({**RELEASE_MANIFEST, "buildNumber": 140, "sdk_version": "2.3.0.140"}, "published Axiom release"),
        ):
            with self.subTest(manifest=manifest), patch.object(wecom, "gh_json", side_effect=[RELEASE, manifest]):
                with self.assertRaisesRegex(ValueError, error):
                    wecom.release_message(ENV)

    def test_web_rejects_identity_with_wrong_source_or_run_id_as_build_number(self):
        for identity in (
            {**WEB_IDENTITY, "revision": PREVIOUS}, {**WEB_IDENTITY, "buildNumber": int(RUN)},
        ):
            with self.subTest(identity=identity), self.assertRaisesRegex(ValueError, "publication run"):
                wecom.release_message({**WEB_ENV, "WEB_IDENTITY": json.dumps(identity)})

    @patch.object(wecom, "commit_subjects", return_value=["Web API update"])
    @patch.object(wecom, "gh_json")
    def test_web_message_uses_captured_npm_preview_or_stable_baseline(self, gh, commits):
        for version in ("2.2.0-web.49609648000.1", "2.2.0"):
            with self.subTest(version=version):
                content = wecom.release_message({
                    **WEB_ENV, "WEB_BASELINE": json.dumps({"version": version, "revision": PREVIOUS}),
                })
                self.assertIn(f"**Axiom Web SDK {WEB_IDENTITY['version']} 预览版已发布到 npm**", content)
                self.assertIn(BUILD_AND_SOURCE, content)
                self.assertIn(f"本次更新（自 {version}）", content)
                self.assertIn(COMPARE, content)
                self.assertTrue(content.endswith("- Web API update"))
        gh.assert_not_called()
        commits.assert_called_with(PREVIOUS, CURRENT)

    @patch.object(wecom, "commit_subjects", return_value=["Web API update"])
    @patch.object(wecom, "tag_revision", return_value=PREVIOUS)
    @patch.object(wecom, "gh_json", side_effect=[
        {"created_at": "2026-12-15T00:00:00Z"}, [[RELEASE], [PREVIOUS_RELEASE]],
        {"format": "axiom-consumer-release-v1", "source_revision": PREVIOUS,
         "version": "2.2.0", "buildNumber": 123, "sdk_version": "2.2.0.123",
         "assets": {wecom.WEB_ASSET: "c" * 64}},
    ])
    def test_web_without_npm_baseline_verifies_last_stable_github_web_sdk(self, gh, tag, commits):
        content = wecom.release_message(WEB_ENV)
        self.assertIn("本次更新（自 2.2.0.123）", content)
        self.assertIn(COMPARE, content)
        self.assertEqual(gh.call_args.args[:3], ("release", "download", "v2.2.0"))
        tag.assert_called_once_with("v2.2.0")
        commits.assert_called_once_with(PREVIOUS, CURRENT)

    @patch.object(wecom, "commit_subjects")
    @patch.object(wecom, "gh_json", side_effect=[{"created_at": "2026-12-15T00:00:00Z"}, [[]]])
    def test_missing_baseline_is_explicit_and_does_not_invent_a_range(self, gh, commits):
        content = wecom.release_message(WEB_ENV)
        self.assertIn(BUILD_AND_SOURCE, content)
        self.assertIn("未找到可验证的上次发布版本", content)
        self.assertNotIn("/compare/", content)
        commits.assert_not_called()

    def test_same_revision_keeps_compare_and_says_source_is_unchanged(self):
        self.assertEqual(wecom.commit_subjects(CURRENT, CURRENT), [])
        content = wecom.format_message("Preview", "Links", {"version": "2.2.0", "revision": CURRENT}, CURRENT, [])
        self.assertIn(f"{CURRENT}...{CURRENT}", content)
        self.assertIn("两次发布使用相同源码", content)

    def test_bounded_nonempty_markdown_retains_full_compare(self):
        baseline = {"version": "2.2.0", "revision": PREVIOUS}
        for subjects in (
            ["Change " + str(index) for index in range(wecom.MAX_CHANGES + 1)],
            ["这个非常长的提交" * 100] * wecom.MAX_CHANGES,
        ):
            with self.subTest(subject=subjects[0][:7]):
                content = wecom.format_message("Preview", "Links", baseline, CURRENT, subjects)
                self.assertLessEqual(len(content.encode("utf-8")), 4096)
                self.assertEqual(content.count(COMPARE), 1)
                self.assertIn("\n- " + subjects[0][:7], content)
                self.assertTrue(content.endswith("其余变更见完整对比。"))

    def test_preview_tarball_supplies_build_and_source_for_message(self):
        version = WEB_IDENTITY["version"]
        package = json.dumps({"name": wecom.PACKAGE_NAME, "version": version, "buildNumber": 139}).encode()
        manifest = {
            "format": "axiom-sdk-preview-v1", "kind": "js-sdk", "source_revision": CURRENT,
            "version": "2.3.0", "buildNumber": 139, "sdk_version": "2.3.0.139",
            "files": {"package.json": hashlib.sha256(package).hexdigest()},
            "npm_preview": {"name": wecom.PACKAGE_NAME, "version": version, "tag": "web-preview",
                            "run_id": RUN, "run_attempt": "1"},
        }
        with tempfile.TemporaryDirectory() as directory:
            archive = Path(directory) / "package.tgz"
            with tarfile.open(archive, "w:gz") as output:
                for name, content in (("package.json", package), ("manifest.json", json.dumps(manifest).encode())):
                    entry = tarfile.TarInfo(f"package/{name}")
                    entry.size = len(content)
                    output.addfile(entry, io.BytesIO(content))
            published = wecom.preview_identity(archive, {**ENV, "VERSION": version})
            self.assertEqual(published, WEB_IDENTITY)
            content = wecom.release_message({
                **WEB_ENV, "WEB_IDENTITY": json.dumps(published),
                "WEB_BASELINE": json.dumps({"version": "2.3.0", "revision": CURRENT}),
            })
            self.assertIn(BUILD_AND_SOURCE, content)
            with self.assertRaisesRegex(ValueError, "identity differ"):
                wecom.read_npm_identity(archive, "2.2.0-web.49609648001.1")

    @patch.object(wecom, "read_npm_identity")
    @patch.object(wecom.subprocess, "check_output")
    def test_npm_capture_picks_preview_then_stable_and_preserves_absence(self, command, read):
        for tags, expected in (
            ({"web-preview": "2.2.0-web.49609648000.1", "latest": "2.2.0"}, "2.2.0-web.49609648000.1"),
            ({"latest": "2.2.0"}, "2.2.0"),
            ({}, None),
        ):
            with self.subTest(tags=tags):
                command.reset_mock()
                read.reset_mock()
                command.side_effect = [json.dumps(tags).encode(), b""]
                read.return_value = {"version": expected, "revision": PREVIOUS, "buildNumber": 123}
                baseline = wecom.capture_npm_baseline()
                if expected:
                    self.assertEqual(baseline, {"version": expected, "revision": PREVIOUS})
                    self.assertEqual(read.call_args.args[1], expected)
                    self.assertEqual(command.call_args.args[0][1:3], ["pack", f"@mostorm/axiom@{expected}"])
                else:
                    self.assertIsNone(baseline)
                    read.assert_not_called()
                    command.assert_called_once()

    @patch.object(wecom.subprocess, "check_output")
    def test_only_structured_missing_package_is_an_absent_npm_baseline(self, command):
        for code in ("E404", "E401", "E503"):
            with self.subTest(code=code):
                command.side_effect = subprocess.CalledProcessError(
                    1, "npm", output=json.dumps({"error": {"code": code}}).encode()
                )
                if code == "E404":
                    self.assertIsNone(wecom.capture_npm_baseline())
                else:
                    with self.assertRaisesRegex(ValueError, "Could not verify"):
                        wecom.capture_npm_baseline()

    @patch("tools.release.wecom_release.http.client.HTTPSConnection")
    def test_sends_one_utf8_markdown_request_to_wecom(self, connect):
        connection = connect.return_value
        with io.BytesIO(b'{"errcode":0}') as response:
            response.status = 200
            connection.getresponse.return_value = response
            content = "**Axiom SDK 已发布**"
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
            message = Path(directory) / "message.md"
            message.write_text("fixture", encoding="utf-8")
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                self.assertEqual(main(["send", str(message)], {}), 1)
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


class WeComWorkflowTest(unittest.TestCase):
    def test_two_publication_routes_wait_for_success_and_skip_unrelated_ci(self):
        job = WORKFLOW.read_text(encoding="utf-8").split("\n  notify-wecom:\n", 1)[1]
        expression = " ".join(job.split("if: >-\n", 1)[1].split("\n    needs:", 1)[0].split())
        expression = re.sub(r"needs\.([a-z-]+)\.result", r'needs["\1"].result', expression)
        full = {"publish": "success", "publish-npm": "success", "publish-rn-npm": "success", "publish-mcp": "success", "publish-protocol": "success"}
        web = {"publish-web-preview": "success", "publish-protocol": "success"}
        cases = [
            ("push", "refs/tags/v2.3.0", {}, full | {"mcp":"false","publish-mcp":"skipped"}, False, True),
            ("push", "refs/tags/v2.3.0", {}, full | {"mcp":"false","rn":"false","publish-mcp":"skipped","publish-rn-npm":"skipped"}, False, True),
            ("push", "refs/tags/v2.3.0", {}, full | {"mcp":"false"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish-mcp":"skipped"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"mcp":""}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full, False, True),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish-rn-npm":"skipped"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"rn":"false", "publish-rn-npm":"skipped"}, False, True),
            ("push", "refs/tags/v2.3.0", {}, full | {"rn":"false"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"rn":""}, False, False),
            ("workflow_dispatch", "refs/tags/v2.3.0", {"publish_release": True, "web_preview": "off"}, full, False, True),
            ("workflow_dispatch", "refs/heads/main", {"web_preview": "publish"}, web, False, True),
            ("workflow_dispatch", "refs/tags/v2.3.0", {"publish_release": True, "web_preview": "validate"},
             full, False, False),
            ("workflow_dispatch", "refs/tags/v2.3.0", {"publish_release": True, "web_preview": "off",
                                                       "browser_probe_only": True}, full, False, False),
            ("workflow_dispatch", "refs/heads/main", {"web_preview": "validate"}, web, False, False),
            ("workflow_dispatch", "refs/heads/main", {"browser_probe_only": True}, web, False, False),
            ("workflow_dispatch", "refs/heads/feature", {"web_preview": "publish"}, web, False, False),
            ("pull_request", "refs/pull/178/merge", {}, full | web, False, False),
            ("workflow_dispatch", "refs/heads/main", {}, {}, False, False),
            ("workflow_dispatch", "refs/heads/main", {"web_preview": "publish"},
             {"publish-web-preview": "failure"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish-mcp": "failure"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish-rn-npm": "failure"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish-npm": "failure"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish": "failure"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full | {"publish-protocol": "failure"}, False, False),
            ("workflow_dispatch", "refs/heads/main", {"web_preview": "publish"}, web | {"publish-protocol": "failure"}, False, False),
            ("push", "refs/tags/v2.3.0", {}, full, True, False),
        ]
        script = """
const expression = process.argv[1];
const contexts = JSON.parse(process.argv[2]);
const run = new Function('github', 'inputs', 'needs', 'cancelled', 'startsWith', 'return !!(' + expression + ')');
for (const [event_name, ref, inputs, results, cancelled, expected] of contexts) {
    const github = {repository: 'Mostorm-Labs/axiom', event_name, ref};
    const needs = Object.fromEntries(['publish', 'publish-npm', 'publish-rn-npm', 'publish-mcp', 'publish-web-preview', 'publish-protocol']
        .map(job => [job, {result: results[job] || 'skipped'}]));
    needs.identity = {outputs: {include_rn: results.rn ?? 'true', include_mcp: results.mcp ?? 'true'}};
    if (run(github, inputs, needs, () => cancelled, (value, prefix) => value.startsWith(prefix)) !== expected) {
        throw new Error(JSON.stringify({github, inputs, results, cancelled, expected}));
    }
}
"""
        subprocess.run(["node", "-e", script, expression, json.dumps(cases)], check=True)

    def test_retry_checks_paginated_job_history_before_exposing_the_webhook(self):
        job = WORKFLOW.read_text(encoding="utf-8").split("\n  notify-wecom:\n", 1)[1]
        prior, send = job.split("      - name: Send WeCom notification", 1)
        self.assertIn("if: github.run_attempt > 1", prior)
        self.assertIn("gh api --paginate", prior)
        self.assertIn('filter=all', prior)
        self.assertIn('.conclusion == "success"', prior)
        self.assertNotIn("WECOM_ROBOTS_KEY", prior)
        self.assertIn("if: steps.prior.outputs.accepted != 'true'", send)


class Build241NoticeTest(unittest.TestCase):
    """No outbound requests. Use the real template, guard and response parser."""

    def setUp(self):
        from tools.release import notify_241, recover_241
        self.notice, self.original = notify_241, recover_241
        self.stack = contextlib.ExitStack()
        self.addCleanup(self.stack.close)
        self.env = dict(GITHUB_REPOSITORY=wecom.REPO, GITHUB_REPOSITORY_ID='1306396623',
                        GITHUB_WORKFLOW_REF=wecom.REPO + '/.github/workflows/sdk-notify-241.yml@refs/heads/main',
                        GITHUB_REF='refs/heads/main', GITHUB_SHA='c'*40, GITHUB_WORKFLOW_SHA='c'*40,
                        GITHUB_EVENT_NAME='workflow_dispatch', GITHUB_ACTOR='luckievan', GITHUB_ACTOR_ID='136231429',
                        GITHUB_TRIGGERING_ACTOR='luckievan', GITHUB_RUN_NUMBER='1', GITHUB_RUN_ATTEMPT='1',
                        GITHUB_RUN_ID='9999', GITHUB_JOB='notify', RUNNER_ENVIRONMENT='github-hosted',
                        RUNNER_OS='Linux', RUNNER_ARCH='X64', RUNNER_TEMP=self.stack.enter_context(tempfile.TemporaryDirectory()))
        self.api = self.stack.enter_context(patch.object(notify_241, 'api'))
        self.http = self.stack.enter_context(patch.object(wecom.http.client, 'HTTPSConnection')).return_value

    def test_dispatch_and_secret_boundary(self):
        workflow = WORKFLOW.with_name(self.notice.WORKFLOW).read_text()
        self.assertEqual(workflow.count('secrets.'), 1)
        prior, send = workflow.split('      - name: Send WeCom notification')
        self.assertIn('WECOM_ROBOTS_KEY: ${{ secrets.WECOM_ROBOTS_KEY }}', send)
        self.assertNotIn('WECOM_ROBOTS_KEY', prior)
        self.assertNotIn('GH_TOKEN', send)
        self.assertNotRegex(workflow, r': write|secrets: inherit|npm publish|uses: .*sdk-execute')
        self.assertEqual(re.findall(r'^  (\w+):', workflow.split('permissions:')[0], re.M), ['workflow_dispatch'])
        for check in ('inputs.confirm', 'github.workflow_sha == github.sha', "github.run_number == '1'",
                      "github.run_attempt == '1'", 'ubuntu-24.04', 'cancel-in-progress: false', 'fetch-depth: 0'):
            self.assertIn(check, prior)
        self.notice.scope(self.env)
        for key in self.env.keys() - {'RUNNER_TEMP'}:
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.notice.scope({**self.env, key: '2' if key in ('GITHUB_RUN_NUMBER', 'GITHUB_RUN_ATTEMPT') else 'wrong'})

    def test_approval_requires_real_selected_checks_for_the_reviewed_merge(self):
        n = self.notice
        env = dict(self.env, GATE_RUN='123', TESTED_MERGE='a'*40)
        check = dict(name='pr-gate', conclusion='success', head_sha='b'*40, runner_id=5,
                     steps=[dict(name='Validate selected jobs', conclusion='success')])
        commits = {'HEAD': env['GITHUB_SHA'], 'HEAD^1': n.BASE, 'HEAD^2': 'b'*40}
        with (patch.object(wecom, 'git', side_effect=lambda _, ref: commits[ref]),
              patch.object(self.original.signed, 'tested') as tested):
            self.api.return_value = dict(total_count=1, jobs=[check])
            n.reviewed(env)
            tested.assert_called_once_with(env['GITHUB_SHA'], env['TESTED_MERGE'], 123)
            for delta in (dict(head_sha='d'*40), dict(runner_id=0), dict(steps=[]), dict(conclusion='failure')):
                self.api.return_value = dict(total_count=1, jobs=[check | delta])
                with self.assertRaises(ValueError):
                    n.reviewed(env)
            with self.assertRaises(ValueError):
                n.reviewed(env | dict(TESTED_MERGE='not a commit'))
            with self.assertRaises(ValueError):
                n.reviewed(env | dict(GATE_RUN='123/other'))

    def test_only_first_live_dispatch_and_no_other_tag_run(self):
        tag = dict(total_count=2, workflow_runs=[dict(id=i, status='completed', run_attempt=1)
                                                 for i in (self.original.RUN, self.notice.RECOVERY)])
        run = dict(id=9999, run_number=1, run_attempt=1, head_sha='c'*40, head_branch='main', status='in_progress',
                   actor=dict(id=136231429), triggering_actor=dict(id=136231429), event='workflow_dispatch',
                   path='.github/workflows/' + self.notice.WORKFLOW, repository=dict(id=1306396623),
                   head_repository=dict(id=1306396623))

        def check(releases=tag, current=run, count=1, tip='c'*40):
            self.api.side_effect = [releases, dict(total_count=count, workflow_runs=[current]), dict(commit=dict(sha=tip))]
            self.notice.unique(self.env)
        check()
        for delta in (dict(status='completed'), dict(run_number=2), dict(run_attempt=2), dict(id=1),
                      dict(head_branch='other'), dict(triggering_actor=dict(id=1))):
            with self.assertRaises(ValueError):
                check(current=run | delta)
        for args in (dict(count=2), dict(tip='b'*40), dict(releases=tag | dict(total_count=3))):
            with self.assertRaises(ValueError):
                check(**args)

    def test_both_skips_and_exact_recovery_readback(self):
        n, r = self.notice, self.original
        skipped = dict(id=160531864268, name='sdk / Notify WeCom of the SDK publication',
                       status='completed', conclusion='skipped', steps=[])
        repair = dict(id=n.RECOVERY, run_number=242, run_attempt=1, event='workflow_dispatch',
                      path='.github/workflows/sdk-preview-release.yml', actor=dict(login='luckievan'),
                      triggering_actor=dict(login='luckievan'), head_branch=r.TAG, head_sha=r.SHA,
                      repository=dict(id=1306396623), head_repository=dict(id=1306396623),
                      status='completed', conclusion='success', referenced_workflows=[dict(
                          path=wecom.REPO + '/.github/workflows/sdk-execute.yml@main', ref='refs/heads/main', sha=n.BASE)])
        success = dict(id=160561287046, run_id=n.RECOVERY, name='sdk / recover-241', head_sha=r.SHA,
                       runner_id=1, runner_group_name='GitHub Actions', run_attempt=1, status='completed',
                       conclusion='success', steps=[dict(number=i, conclusion='success', name=(
                           'Verify Web and deliver only missing members with exact readback' if i == 14 else 'step'))
                                                   for i in range(1, 16)])
        other = [dict(id=i, name='unrelated', steps=[]) for i in range(25)]

        def check(old=skipped, run=repair, job=success, later=skipped | dict(id=160561294842)):
            self.api.side_effect = [dict(jobs=[old]), {}, run, dict(jobs=[later, job, *other], total_count=27)]
            with patch.object(r, 'verify_run') as verify:
                n.delivery()
                verify.assert_called_once()
        check()
        for args in (dict(old=skipped | dict(conclusion='success')),
                     dict(later=skipped | dict(id=160561294842, steps=[dict(name='Send WeCom notification')])),
                     dict(run=repair | dict(head_sha='b'*40)), dict(run=repair | dict(conclusion='failure')),
                     dict(job=success | dict(steps=success['steps'][:13])),
                     dict(job=success | dict(run_attempt=2))):
            with self.assertRaises(ValueError):
                check(**args)

    def test_only_the_original_full_template_and_manifest(self):
        n, r = self.notice, self.original
        hashes = {str(i) + '.zip': 'c'*64 for i in range(9)}
        raw = json.dumps(dict(assets=hashes)).encode()
        names = hashes | {'release.json': hashlib.sha256(raw).hexdigest(), 'SHA256SUMS': 'd'*64}
        items = [(i, name, 10, 'sha256:' + h) for i, (name, h) in enumerate(names.items())]
        assets = [dict(id=i, name=name, size=size, digest=h, state='uploaded') for i, name, size, h in items]
        ref = dict(ref=r.REF, object=dict(type='tag', sha=r.OBJECT))
        release = dict(RELEASE, id=r.RELEASE, tag_name=r.TAG, name='Axiom SDK 2.10.8.241', assets=assets,
                       html_url=wecom.REPO_URL+'/releases/tag/'+r.TAG)
        manifest = dict(RELEASE_MANIFEST, version=r.VERSION, sdk_version='2.10.8.241', buildNumber=241,
                        source_revision=r.SHA)
        with (patch.object(wecom, 'git', return_value=r.OBJECT), patch.object(wecom, 'tag_revision', return_value=r.SHA),
              patch.object(wecom, 'gh_json', side_effect=[release, manifest, [[release]]]),
              patch.object(subprocess, 'check_output', return_value=raw),
              patch.object(n, 'ASSETS', hashlib.sha256(r.canonical(items)).hexdigest())):
            self.api.side_effect = [ref, release]
            expected = wecom.format_message('Axiom SDK 2.10.8.241 正式发布',
                f"[GitHub 发布页]({release['html_url']}) · [发布记录]({wecom.REPO_URL}/actions/runs/51917728750)\n"
                f'构建号 241 · 源码 [{r.SHA[:12]}]({wecom.REPO_URL}/commit/{r.SHA})', None, r.SHA, []).encode()
            with patch.object(n, 'MESSAGE', hashlib.sha256(expected).hexdigest()):
                self.assertEqual(n.announcement(), expected)
            assets[0]['size'] += 1
            self.api.side_effect = [ref, release]
            with self.assertRaises(ValueError):
                n.announcement()
        self.http.request.assert_not_called()

    def test_consume_once_on_success_timeout_or_ambiguous_response(self):
        n = self.notice
        body = b'fixture'
        env = self.env | dict(WECOM_ROBOTS_KEY=MOCK_KEY)
        with (patch.object(n, 'MESSAGE', hashlib.sha256(body).hexdigest()), patch.object(n, 'reviewed'),
              patch.object(n, 'announcement', return_value=body), patch.object(n, 'delivery'), patch.object(n, 'unique')):
            for reply in (b'{"errcode":0}', b'{"errcode":false}', b'{"errcode":1}', b'invalid', None):
                self.http.reset_mock()
                self.http.getresponse.side_effect = TimeoutError(MOCK_KEY) if reply is None else None
                response = io.BytesIO(reply or b'')
                response.status = 200
                self.http.getresponse.return_value = response
                log = io.StringIO()
                with contextlib.redirect_stderr(log), contextlib.redirect_stdout(log):
                    self.assertEqual(n.main('prepare', self.env), 0)
                    self.http.request.assert_not_called()
                    self.assertEqual(n.main('send', env), 0 if reply == b'{"errcode":0}' else 1)
                    self.assertEqual(n.main('send', env), 1)
                self.assertNotIn(MOCK_KEY, log.getvalue())
                self.assertEqual('errcode=0' in log.getvalue(), reply == b'{"errcode":0}')
                self.http.request.assert_called_once()
            self.http.reset_mock()
            with patch.object(n, 'announcement', return_value=b'changed'):
                n.execute('prepare', self.env)
            with self.assertRaises(ValueError):
                n.execute('send', env)
            self.http.request.assert_not_called()
