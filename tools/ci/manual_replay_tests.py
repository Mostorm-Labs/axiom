"""Tests for the optional historical corpus, excluded from normal PR checks."""
from pathlib import Path
from unittest.mock import patch

from tools.ci import impact as api
from tools.ci.test_impact import Repository


class ManualReplayTests(Repository):
    def test_frozen_replay_must_not_be_emptied_or_weakened(self):
        trusted = Path(__file__).with_name("policy") / "history.tsv"
        rows = trusted.read_text().splitlines()
        self.assertGreaterEqual(len(api.history(trusted)), 30)
        candidate = api.POLICY / "history.tsv"
        variants = [rows[:1], rows[:-1]]
        variants.append([rows[0], *(row.rsplit("\t", 1)[0] + "\t-" for row in rows[1:])])
        for field, value in ((2, ""), (7, "unverified")):
            changed = rows[1].split("\t")
            changed[field] = value
            variants.append([rows[0], "\t".join(changed), *rows[2:]])
        for lines in variants:
            candidate.write_text("\n".join(lines))
            with patch.object(api, "compare") as compare, self.assertRaises(ValueError):
                api.replay(trusted)
            compare.assert_not_called()
