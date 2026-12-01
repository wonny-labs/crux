#!/usr/bin/env python3
"""Keep the decision record index and the amendment links in step.

docs/decisions/README.md lists every record, and an amended record's status
line links the record that amends it ("Convention" in that README). This test
checks the index against the record files and checks the amendments that
ADR-0032 makes.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DECISIONS = ROOT / "docs" / "decisions"
README = DECISIONS / "README.md"
ADR_0032 = "0032-one-repository-for-crux-and-its-framework.md"


def status_line(path):
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("Status:"):
            return line
    return ""


def record_files():
    return sorted(p for p in DECISIONS.glob("[0-9][0-9][0-9][0-9]-*.md"))


class DecisionRecordIndexTest(unittest.TestCase):
    def test_every_record_is_listed_in_the_index(self):
        index = README.read_text(encoding="utf-8")
        for record in record_files():
            with self.subTest(record=record.name):
                self.assertIn(f"]({record.name})", index)

    def test_the_index_names_the_next_free_number(self):
        index = README.read_text(encoding="utf-8")
        highest = max(int(p.name[:4]) for p in record_files())
        match = re.search(r"The next new record is (\d{4})", index)
        self.assertIsNotNone(match, "README.md must name the next new record")
        self.assertEqual(int(match.group(1)), highest + 1)


class Adr0032AmendmentTest(unittest.TestCase):
    def test_adr_0032_exists_with_a_status_line(self):
        record = DECISIONS / ADR_0032
        self.assertTrue(record.is_file(), f"missing {record}")
        self.assertTrue(status_line(record), "ADR-0032 needs a Status: line")

    def test_amended_records_link_adr_0032_in_their_status_line(self):
        for prefix in ("0001-", "0004-"):
            (record,) = DECISIONS.glob(f"{prefix}*.md")
            with self.subTest(record=record.name):
                line = status_line(record)
                self.assertIn("Amended by", line)
                self.assertIn(f"]({ADR_0032})", line)

    def test_index_rows_of_amended_records_name_adr_0032(self):
        rows = README.read_text(encoding="utf-8").splitlines()
        for number in ("0001", "0004"):
            (row,) = [r for r in rows if r.startswith(f"| [{number}]")]
            with self.subTest(record=number):
                self.assertIn("ADR-0032", row)


if __name__ == "__main__":
    unittest.main()
