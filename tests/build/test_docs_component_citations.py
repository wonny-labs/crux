#!/usr/bin/env python3
"""Keep the source citations of component reference pages pointing at the cited code.

A contract page that cites `path:first-last` sends the reader to those lines. When the
code moves, the numbers go stale silently. Each entry below names a page, a cited file and
the text that one citation must cover. The entries of one page and file are listed in the
order in which the page cites that file, so the n-th citation is checked against the n-th
entry, and a citation that points at other cited code in the same file fails.

The Time design names some functions as that design used them. It must send the reader to
the migration tables. Every such crux_ name must be in the first column of one of those
tables (only the table rows of the two migration sections count), or be one of the names
that the design's note lists itself because no table has them.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# (page, cited file, text the cited lines must hold), in page order per page and file
CITATIONS = [
    ("docs/gpio-contract.md", "zephyr/CMakeLists.txt", "components/gpio/ports/zephyr"),
    ("docs/i2c-contract.md", "zephyr/CMakeLists.txt", "components/i2c/ports/zephyr"),
    ("docs/spi-contract.md", "zephyr/CMakeLists.txt", "components/spi/ports/zephyr"),
    ("docs/file-contract.md", "tests/native/file_fatfs/main.c",
     'crux_file_open("absent", CRUX_FILE_READ_WRITE, &file), CRUX_FILE_ERR_NOT_FOUND'),
    ("docs/file-contract.md", "tests/native/file_fatfs/main.c", "EOF itself is a valid offset"),
    ("docs/file-contract.md", "components/file/ports/linux/file_linux.c",
     "crux_file_impl_seek(size_t s, uint64_t o)"),
    ("docs/file-contract.md", "components/file/ports/zephyr/file_native.c",
     "crux_file_impl_seek(size_t s, uint64_t offset)"),
    ("docs/file-contract.md", "components/file/ports/zephyr/file_native.c",
     "fs_write(&handles[s], b, l)"),
    ("docs/file-contract.md", "components/file/src/file.c", "if (s == CRUX_FILE_POOL_SIZE)"),
    ("docs/file-contract.md", "components/file/src/file.c", "CRUX_FILE_POOL_SIZE >= 4"),
    ("docs/time-contract.md", "tests/time/zephyr/main.c",
     "crux_realtime_set(&loaded, CRUX_REALTIME_SOURCE_RTC"),
]

TIME_DESIGN = "docs/design/time-design.md"
TIME_DESIGN_LINKS = (
    "../time-contract.md#public-time-api",
    "../time-contract.md#unified-time-migration-issue-87",
    "../time-busy-wait.md#build-ownership-and-verification",
)
# page -> heading of the section that holds its migration table
TIME_MIGRATION_TABLES = {
    "docs/time-contract.md": "## Unified Time migration (Issue #87)",
    "docs/time-busy-wait.md": "## Build ownership and verification",
}
TIME_PUBLIC_HEADERS = ("components/time/include/crux", "components/thread/include/crux")
# Design names that no migration table lists; the design's note must name each one.
TIME_UNLISTED = ("crux_time_instant_t", "monotonic.h")


def citations(text, cited):
    """Return (first, last) for each `cited:first[-last]`; an en dash also marks a range."""
    pattern = re.compile(r"(?<![\w/.-])" + re.escape(cited) + r":(\d+)(?:[-–](\d+))?\b")
    return [(int(m.group(1)), int(m.group(2) or m.group(1))) for m in pattern.finditer(text)]


def first_column_names(page, heading):
    """Return the crux_ names in the first column of the table rows of one section."""
    lines = (ROOT / page).read_text(encoding="utf-8").splitlines()
    start = lines.index(heading)
    names = set()
    for line in lines[start + 1:]:
        if line.startswith("## "):
            break
        if line.startswith("|"):
            names.update(re.findall(r"\bcrux_[a-z0-9_]+\b", line.split("|")[1]))
    return names


class ComponentCitationTest(unittest.TestCase):
    def test_each_citation_covers_its_own_cited_code(self):
        problems = []
        groups = {}
        for page, cited, expected in CITATIONS:
            groups.setdefault((page, cited), []).append(expected)
        for (page, cited), expected_texts in groups.items():
            text = (ROOT / page).read_text(encoding="utf-8")
            lines = (ROOT / cited).read_text(encoding="utf-8").splitlines()
            found = citations(text, cited)
            if len(found) != len(expected_texts):
                problems.append(f"{page}: {len(found)} citations of {cited}, "
                                f"{len(expected_texts)} expected")
                continue
            for (first, last), expected in zip(found, expected_texts):
                span = "\n".join(lines[first - 1:last])
                if last > len(lines) or expected not in span:
                    problems.append(f"{page}: {cited}:{first}-{last} does not hold {expected!r}")
        self.assertEqual([], problems, "\n" + "\n".join(problems))

    def test_time_design_links_the_contract_and_migration_tables(self):
        text = (ROOT / TIME_DESIGN).read_text(encoding="utf-8")
        for link in TIME_DESIGN_LINKS:
            self.assertIn(f"]({link})", text)

    def test_every_design_name_outside_the_headers_is_mapped_or_in_the_note(self):
        design = (ROOT / TIME_DESIGN).read_text(encoding="utf-8")
        headers = "".join(
            path.read_text(encoding="utf-8")
            for folder in TIME_PUBLIC_HEADERS
            for path in sorted((ROOT / folder).glob("*.h")))
        mapped = set()
        for page, heading in TIME_MIGRATION_TABLES.items():
            mapped |= first_column_names(page, heading)
        names = sorted(set(re.findall(r"\bcrux_[a-z0-9_]+\b", design)))
        unmapped = [name for name in names
                    if not re.search(rf"\b{name}\b", headers) and name not in mapped]
        self.assertEqual(sorted(n for n in TIME_UNLISTED if n.startswith("crux_")), unmapped)
        note = design.split("\n## ", 1)[0]
        for name in TIME_UNLISTED:
            self.assertIn(f"`{name}`", note)

    def test_citations_finds_ranges_and_single_lines(self):
        text = "see `a/b.c:3-5`, `a/b.c:9` and `a/b.c:6–7`, not `a/b.cc:1` or `x/a/b.c:2`"
        self.assertEqual([(3, 5), (9, 9), (6, 7)], citations(text, "a/b.c"))


if __name__ == "__main__":
    unittest.main()
