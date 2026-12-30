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
        self.rows = [row(1, "v2.10.12"), row(2, "v2.11.0", True)]
        self.calls = []
        self.enterContext(patch.object(check.sys, "argv", ["preflight"]))
        for name in ("Journal", "upload", "notify", "update", "verify", "api"):
            forbidden = self.enterContext(patch.object(check.mosapi, name))
            self.addCleanup(forbidden.assert_not_called)

    def get(self, path):
        self.calls.append(path)
        if path.startswith("updates/"):
            key = int(path.split("?")[0].split("/")[1])
            return dict(data=next(row for row in self.rows if row["id"] == key))
        self.assertTrue(path.startswith(check.QUERY))
        rows = self.rows
        if "filters[version]" in path:
            version = path.split("[$eq]=")[-1].split("&")[0]
            rows = [r for r in rows if r["attributes"]["version"] == version]
        page = int(path.split("pagination[page]=")[1].split("&")[0])
        return dict(data=rows[25*(page-1):25*page], meta=dict(pagination=dict(
            total=len(rows), page=page, pageSize=25, pageCount=(len(rows)+24)//25)))

    def run_check(self, code, get=None):
        output = io.StringIO()
        with patch.object(check.mosapi, "request", side_effect=get or self.get), patch("sys.stdout", output):
            self.assertEqual(check.main(), code)
        self.assertNotIn("sensitive", output.getvalue())
        return json.loads(output.getvalue())

    def test_clear_with_verified_samples(self):
        for record in self.rows:
            record["attributes"].update(slug="other", otaFiles=[])
        result = self.run_check(0)
        self.assertEqual(result["result"], "visible-version-free")
        self.assertEqual(result["folder562"], "not-audited")
        self.assertEqual(result["backend_queue"], "not-audited")

    def test_missing_visibility(self):
        published, draft = self.rows
        for rows, reason in (([], "draft-visibility"), ([published], "draft-visibility"),
                             ([draft], "published-visibility")):
            self.rows = rows
            self.assertEqual(self.run_check(2)["missing"], reason)
        self.rows = [published, draft]
        draft["attributes"]["products"]["data"][0]["id"] = 658
        self.assertEqual(self.run_check(2)["missing"], "draft-visibility")

    def test_conflicts_across_pages(self):
        self.rows.extend(row(i, check.TAG, i == 28) for i in range(3, 29))
        result = self.run_check(1)
        self.assertEqual((result["matches"], result["attachments"]), (26, 208))

    def test_incomplete(self):
        for error in (PermissionError("sensitive"), TimeoutError(), ValueError()):
            self.assertEqual(self.run_check(2, error)["missing"], "exact-preview")
        self.rows = [self.rows[0]] * 26
        self.assertEqual(self.run_check(2)["missing"], "product-pagination")

    def test_bad_attachment(self):
        self.rows.append(row(3, check.TAG, True))
        self.rows[-1]["attributes"]["otaFiles"][0]["file"] = None
        self.assertEqual(self.run_check(1)["missing"], "target-media")

    def test_snapshot_drift(self):
        def change(path):
            if path.startswith("updates/"):
                self.rows[0]["attributes"]["version"] = "v2.11.1"
            return self.get(path)
        self.assertNotEqual(self.run_check(2, change)["missing"], None)

    def test_exact_filter_disagreement(self):
        self.rows.append(row(3, check.TAG))
        def hide(path):
            result = self.get(path)
            if "filters[version]" in path:
                result["data"] = []
                result["meta"]["pagination"].update(total=0, pageCount=0)
            return result
        self.assertEqual(self.run_check(1, hide)["matches"], 1)
