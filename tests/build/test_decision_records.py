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

    def test_adr_0032_is_accepted_in_the_record_and_the_index(self):
        line = status_line(DECISIONS / ADR_0032)
        self.assertTrue(line.startswith("Status: **Accepted**"), line)
        rows = README.read_text(encoding="utf-8").splitlines()
        (row,) = [r for r in rows if r.startswith("| [0032]")]
        self.assertIn("| Accepted, 1 December 2026", row)

    def test_adr_0032_has_no_pending_decision_and_lists_every_decision(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        self.assertFalse("Pending" in text, "ADR-0032 still has a pending decision")
        taken = text.split("## Decisions taken", 1)[1]
        for code in (f"M{n}" for n in range(1, 9)):
            with self.subTest(code=code):
                self.assertTrue(code in taken, f"{code} missing from Decisions taken")

    def test_adr_0032_names_the_approved_framework_names(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        for name in (
            "crux_framework_start()",
            "crux_app_",
            "struct crux_app",
            "CONFIG_CRUX_FRAMEWORK",
            "crux::framework",
            "<crux/framework.h>",
            "<crux/app.h>",
            "<crux/app_management.h>",
            "<crux/framework_test.h>",
        ):
            with self.subTest(name=name):
                self.assertTrue(name in text, f"ADR-0032 does not name {name}")

    def test_adr_0032_records_the_confirmed_naming_rules(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        # Approved change (one documentation set): the owner's words moved from the status
        # line to the record's linked history file, as the convention in docs/decisions/README.md allows.
        self.assertIn("history/adr-0032-record.md", status_line(DECISIONS / ADR_0032))
        record = (DECISIONS.parent / "history" / "adr-0032-record.md").read_text(encoding="utf-8")
        self.assertIn("모두 확정", record)
        names = text.split("### Names (M3)", 1)[1].split("\n## ", 1)[0]
        for name in (
            "`crux_`",
            "area word",
            "crux_app_context_t *",
            "crux_framework_",
            "40 characters",
            "31 characters",
            "CRUX_CODESYS_",
            "consumer_poc",
            "docs/naming-registry.md",
            "CONTRIBUTING.md",
        ):
            with self.subTest(name=name):
                self.assertIn(name, names)
        taken = text.split("## Decisions taken", 1)[1]
        for code in (f"N{n}" for n in range(1, 10)):
            with self.subTest(code=code):
                self.assertIn(f"| {code} |", names)
                self.assertIn(code, taken)

    def test_adr_0032_keeps_the_test_header_out_of_the_public_root(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        m3 = [r for r in text.splitlines() if r.startswith("| M3 |")][0]
        public = m3.split("in `framework/include/crux/`", 1)[0]
        self.assertNotIn("framework_test.h", public.rsplit("Public headers", 1)[1])
        self.assertIn("test-only include root", m3)

    def test_adr_0032_n7_registers_guards_and_test_id_with_the_owner_words(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        (n7,) = [r for r in text.splitlines() if r.startswith("| N7 |")]
        for name in (
            "CRUX_WEB_MANAGEMENT_API_H",
            "CRUX_WEB_SESSION_API_H",
            "consumer_poc.periodic",
            "header guards and test names: register only, this time",
        ):
            with self.subTest(name=name):
                self.assertIn(name, n7)

    def test_adr_0032_n8_imports_first_and_records_the_temporary_exception(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        (n8,) = [r for r in text.splitlines() if r.startswith("| N8 |")]
        for words in (
            "integration first",
            "Integrate Crux first, and do the crux-codesys rename and pin move later in one PR?",
            "same pull request",
            "temporary exception",
            "CRUX_APP_EXTENSION",
        ):
            with self.subTest(words=words):
                self.assertIn(words, n8)
        self.assertNotIn("before the import pull request", n8)

    def test_adr_0032_n5_leaves_private_header_names_unprefixed(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        (n5,) = [r for r in text.splitlines() if r.startswith("| N5 |")]
        self.assertIn("private headers under `src/`", n5)

    def test_adr_0032_internal_names_have_no_short_prefix_exception(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        self.assertNotIn("keep `crux_fwk_`", text)

    def test_adr_0032_has_one_starter_image_and_no_applications_folder(self):
        text = (DECISIONS / ADR_0032).read_text(encoding="utf-8")
        for name in (
            "templates/product/app/",
            "app/sysbuild/mcuboot/",
            "applications/<purpose>/",
            "src/main.c",
            "src/app.c",
        ):
            with self.subTest(name=name):
                self.assertIn(name, text)
        for retired in ("applications/managed_controller", "templates/framework-product"):
            with self.subTest(retired=retired):
                self.assertNotIn(retired, text)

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
