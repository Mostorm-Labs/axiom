"""Offline operator, format and immutable source tests."""
from contextlib import redirect_stdout
from dataclasses import replace
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.ci import changelist as notes
from tools.release import changelist as operator, wecom_release

BODY = "**新增**\n- Web 支持调整笔宽。\n\n**升级说明**\n- Web 旧版可保留原值。"
NOTE = notes.Notes("web", "3.0.0", "2.9.0", "a"*40, "b"*40, BODY)


class Changelist(unittest.TestCase):
    def test_canonical_bytes_empty_sections_noise_order_and_duplicates(self):
        draft = ("## 升级说明\r\n- Web 旧版可保留原值。\r\n## 优化\n- \n## 修复\n"
                 "- CI 流水线调整\n- 测试：新增用例\n- 同步版本 3.0.0\n"
                 "## 新增\n- Web  支持调整笔宽。\n- Web 支持调整笔宽")
        self.assertEqual(notes.render(draft, "web"), BODY)
        self.assertEqual(notes.parse(NOTE.encode(), NOTE.version, NOTE.scope), NOTE)
        for data in (NOTE.encode().replace(b"\n", b"\r\n"), NOTE.encode() + b"\n",
                     NOTE.encode().replace(b"web", b"full"), NOTE.encode() + b"\xff",
                     NOTE.encode().replace(b"3.0.0", b"4.0.0"), NOTE.encode().replace(b"2.9.0", b"3.0.0")):
            with self.subTest(data=data), self.assertRaises(ValueError):
                notes.parse(data, NOTE.version, NOTE.scope)

    def test_rejects_invalid_input_and_never_truncates(self):
        for source in ("", "## 新增\n-", "## 新增\n- CI 配置", "## 其它\n- 错误", "- 缺少分组",
                       "## 新增\n- Web 升级 <script>", "## 新增\n- Web 提及 @all",
                       "## 新增\n- Web 链接 [按钮](https://example.org)", "## 新增\n- Web 隐藏\u202e",
                       "## 修复\n- Web 错误\x00字符", "## 新增\n- Web 隐藏\r换行",
                       "## 新增\n- Web 修改 Android 和 iOS", "## 新增\n- Windows 修复启动",
                       "## 新增\n- Web " + "字" * 1024):
            with self.subTest(source=source[:20]), self.assertRaises(ValueError):
                notes.render(source, "web")
        for version in ("../3.0.0", "3.00.0", "v1.2.3", "1.2.3-rc.1"):
            with self.assertRaises(ValueError):
                notes.path(version)
        text = "**新增**\n- Web 中文"
        exact = text + "A" * (notes.MAX_BYTES - len(text.encode()))
        self.assertEqual(notes.render(exact, "web"), exact)
        with self.assertRaises(ValueError):
            notes.render(exact+"A", "web")

    def test_full_baseline_uses_last_published_manifest_not_a_tag_or_draft(self):
        old = dict(tag_name="v2.8.0", id=1, name="Axiom SDK 2.8.0.41", published_at="2026-01-01",
                   draft=False, prerelease=False)
        published = dict(old, tag_name="v2.9.0", name="Axiom SDK 2.9.0.42", id=2, published_at="2026-01-02")
        later = dict(published, id=3, published_at="2026-01-03")
        pages = [[dict(later, draft=True), dict(later, prerelease=True), dict(later, tag_name="web-v2.9.1"),
                  dict(later, tag_name="v3.0.0-rc.1"), old], [published]]
        with patch.object(wecom_release, "github_history", return_value=pages), \
                patch.object(wecom_release, "tag_revision", return_value=NOTE.base), \
                patch.object(wecom_release, "github_release_manifest", return_value={"version":"2.9.0.42"}) as verify:
            self.assertEqual(operator.baseline("full"), ("2.9.0", NOTE.base))
            verify.assert_called_once_with("v2.9.0", NOTE.base)
            verify.return_value = {"version":"2.9.0.43"}
            with self.assertRaises(ValueError):
                operator.baseline("full")

    def test_web_uses_published_latest_even_with_newer_preview(self):
        with patch.object(subprocess, "check_output") as npm, patch.object(wecom_release, "read_npm_identity") as read:
            npm.side_effect = [json.dumps({"latest":"2.9.0", "web-preview":"3.0.0-web.53.1"}).encode(), b""]
            read.return_value = dict(version="2.9.0", revision=NOTE.base)
            self.assertEqual(operator.baseline("web"), ("2.9.0", NOTE.base))
            self.assertIn("@mostorm/axiom@2.9.0", npm.call_args.args[0])
            self.assertIn("--ignore-scripts", npm.call_args.args[0])
            npm.side_effect = [b'{"web-preview":"3.0.0-web.53.1"}']
            with self.assertRaises(ValueError):
                operator.baseline("web")

    def test_preview_is_scoped_and_offline(self):
        web = operator.preview(NOTE, NOTE.source, 266, 42)
        self.assertEqual(list(web), ["企微"])
        self.assertIn("仅 Web", web["企微"])
        full = operator.preview(replace(NOTE, scope="full"), NOTE.source, 266, 42)
        self.assertEqual(set(full), {"企微", "GitHub Release", "MosAPI"})
        for message in full.values():
            self.assertEqual(message.count(BODY), 1)
        with self.assertRaises(ValueError):
            operator.preview(NOTE, "main", 266, 42)


class Operator(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(tmp.name)
        notes.git("init", "-q")
        self.base = self.commit("sdk/web/ink.cpp")
        self.source = self.commit("sdk/web/input.cpp", "runtime/input/shared.cpp", "sdk/windows/editor.cpp",
                                  "runtime/input/tests/test_web.cpp", ".github/workflows/build.yml", "sdk/version.json")
        notes.git("update-ref", "refs/remotes/origin/main", self.source)
        self.baseline = self.enterContext(patch.object(operator, "baseline", return_value=("2.9.0", self.base)))
        self.output = self.enterContext(redirect_stdout(io.StringIO()))

    def commit(self, *paths):
        for filename in paths:
            path = Path(filename)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("fixture")
        notes.git("add", "-A")
        notes.git("-c", "user.name=Fixture", "-c", "user.email=test@example.org", "commit", "-qm", "fixture")
        return operator.revision("HEAD")

    def test_prepare_pins_evidence_and_never_overwrites_on_retry_or_new_main(self):
        operator.prepare(NOTE.version, "web", "origin/main")
        prompt = self.output.getvalue()
        for s in (self.base, self.source, "runtime/input/shared.cpp", "sdk/web/input.cpp"):
            self.assertIn(s, prompt)
        for s in ("windows", "test_web", "workflows", "sdk/version.json"):
            self.assertNotIn(s, prompt)
        self.assertIn("sdk/windows/editor.cpp", operator.product_paths(self.base, self.source, "full"))
        draft = Path(".git/draft.md")
        draft.write_text(BODY)
        target = Path(notes.path(NOTE.version))
        with self.assertRaises(ValueError):
            operator.prepare(NOTE.version, "web", self.source, draft=draft, base="f"*40)
        self.assertFalse(target.exists())
        operator.prepare(NOTE.version, "web", self.source, draft=draft, base=self.base)
        original = target.read_bytes()
        candidate = self.commit()
        newer = self.commit("sdk/web/new.cpp")
        notes.git("update-ref", "refs/remotes/origin/main", newer)
        draft.write_text("## 修复\n- Web 其他改动。")
        with self.assertRaisesRegex(ValueError, "不会覆盖"):
            operator.prepare(NOTE.version, "web", newer, draft=draft, base=self.base)
        self.assertEqual(target.read_bytes(), original)
        operator.check_candidate(newer, NOTE.version, "web", None)
        self.assertIn("sdk/web/new.cpp", self.output.getvalue())
        target.write_text("later main")
        self.commit()
        self.assertEqual(notes.at(candidate, NOTE.version, "web").body, BODY)
        with self.assertRaises(ValueError):
            notes.at(candidate, NOTE.version, "full")
        self.baseline.return_value = ("2.9.1", self.source)
        with self.assertRaisesRegex(ValueError, "基线已变"):
            operator.check_candidate(candidate, NOTE.version, "web", None)

    def test_legacy_absence_differs_from_a_missing_new_note_and_symlinks(self):
        self.assertIsNone(notes.at(self.source, NOTE.version, historical=True))
        modern = self.commit("tools/ci/changelist.py")
        with self.assertRaises(ValueError):
            notes.at(modern, NOTE.version, historical=True)
        target = Path(notes.path(NOTE.version))
        target.parent.mkdir(parents=True)
        target.symlink_to("elsewhere")
        with self.assertRaises(ValueError):
            notes.at(self.commit(), NOTE.version)
