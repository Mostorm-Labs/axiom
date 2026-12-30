import io
import json
import unittest
from unittest.mock import patch

from tools.release import mosapi_preflight as check


def row(key, version, draft=False):
    return dict(id=key, attributes=dict(
        slug="axiom-sdk-" + version, version=version, publishedAt=None if draft else "2026-12-01T00:00:00Z",
        products=dict(data=[dict(id=659)]),
        otaFiles=[dict(type=name, md5="a"*32, file=dict(data=dict(id=key*10+i)))
                  for i, name in enumerate(check.mosapi.FILES)]))


class Preflight(unittest.TestCase):
    def setUp(self):
        self.rows = [row(1, "v2.10.12")]
        self.calls = []
        self.enterContext(patch.object(check.sys, "argv", ["preflight"]))
        for name in ("Journal", "upload", "notify", "update", "verify", "api"):
            forbidden = self.enterContext(patch.object(check.mosapi, name))
            self.addCleanup(forbidden.assert_not_called)

    def get(self, path):
        self.calls.append(path)
        if path.startswith("updates/"):
            return dict(data=self.rows[int(path.split("?")[0].split("/")[1]) - 1])
        self.assertTrue(path.startswith(check.QUERY))
        rows = self.rows
        if "filters[version]" in path:
            rows = [r for r in rows if r["attributes"]["version"] == check.TAG]
        page = int(path.split("pagination[page]=")[1].split("&")[0])
        return dict(data=rows[25*(page-1):25*page], meta=dict(pagination=dict(
            total=len(rows), page=page, pageSize=25, pageCount=(len(rows)+24)//25)))

    def run_check(self, code, get=None):
        output = io.StringIO()
        with patch.object(check.mosapi, "request", side_effect=get or self.get), patch("sys.stdout", output):
            self.assertEqual(check.main(), code)
        self.assertNotIn("sensitive", output.getvalue())
        return json.loads(output.getvalue())

    def test_visible_empty_still_stops(self):
        report = self.run_check(2)
        self.assertEqual(report["matches"], 0)
        self.assertEqual(report["preview"], "visible-with-history")
        self.assertEqual(report["folder562"], "unknown")
        self.assertEqual(report["inflight"], "unknown")

    def test_conflicts_across_pages(self):
        self.rows.extend(row(i, check.TAG, i == 27) for i in range(2, 28))
        result = self.run_check(1)
        self.assertEqual((result["drafts"], result["published"], result["attachments"]), (1, 25, 208))

    def test_incomplete(self):
        for error in (PermissionError("sensitive"), TimeoutError(), ValueError()):
            self.assertEqual(self.run_check(2, error)["preview"], "incomplete")
        self.rows.clear()
        self.assertEqual(self.run_check(2)["preview"], "incomplete")

    def test_bad_attachment_and_duplicate_page(self):
        self.rows.append(row(2, check.TAG, True))
        self.rows[1]["attributes"]["otaFiles"][0]["file"] = None
        self.assertEqual(self.run_check(1)["preview"], "incomplete")
        self.rows = [self.rows[0]] * 26
        self.assertEqual(self.run_check(2)["preview"], "incomplete")

    def test_scope_and_inflight(self):
        facts = dict(matches=0, preview="visible-with-history", draft_scope="complete", folder562=0, inflight=0)
        self.assertEqual(check.classify(facts), ("clear", 0))
        for key in facts:
            partial = facts.copy()
            del partial[key]
            self.assertEqual(check.classify(partial)[1], 2)
        for key in ("folder562", "inflight"):
            self.assertEqual(check.classify(dict(facts, **{key: 1}))[1], 1)

    def test_attachment_drift(self):
        def change(path):
            result = self.get(path)
            if path.startswith("updates/") and self.calls.count(path) == 2:
                result["data"]["attributes"]["otaFiles"][0]["md5"] = "b"*32
            return result
        self.assertEqual(self.run_check(2, change)["preview"], "incomplete")
