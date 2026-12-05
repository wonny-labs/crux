#!/usr/bin/env python3
"""Keep the source citations of component reference pages pointing at the cited code.

A contract page that cites `path:first-last` sends the reader to those lines. When the
code moves, the numbers go stale silently. Each entry below names a page, a cited file and
the text that the cited lines must hold; every citation of that file in the page must
cover at least one of those texts.

The Time design names the functions as that design used them. It must send the reader to
the migration tables that map each name to the one in the public headers.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# page -> cited file -> texts, one of which every citation of that file must cover
CITATIONS = {
    "docs/gpio-contract.md": {
        "zephyr/CMakeLists.txt": ["components/gpio/ports/zephyr"],
    },
    "docs/i2c-contract.md": {
        "zephyr/CMakeLists.txt": ["components/i2c/ports/zephyr"],
    },
    "docs/spi-contract.md": {
        "zephyr/CMakeLists.txt": ["components/spi/ports/zephyr"],
    },
    "docs/file-contract.md": {
        "tests/native/file_fatfs/main.c": [
            'crux_file_open("absent", CRUX_FILE_READ_WRITE, &file), CRUX_FILE_ERR_NOT_FOUND',
            "EOF itself is a valid offset",
        ],
        "components/file/src/file.c": [
            "if (s == CRUX_FILE_POOL_SIZE)",
            "CRUX_FILE_POOL_SIZE >= 4",
        ],
        "components/file/ports/linux/file_linux.c": ["crux_file_impl_seek"],
        "components/file/ports/zephyr/file_native.c": ["crux_file_impl_seek", "fs_write("],
    },
    "docs/time-contract.md": {
        "tests/time/zephyr/main.c": ["crux_realtime_set(&loaded, CRUX_REALTIME_SOURCE_RTC"],
    },
}

TIME_DESIGN = "docs/design/time-design.md"
TIME_MIGRATION_LINKS = (
    "../time-contract.md#unified-time-migration-issue-87",
    "../time-busy-wait.md#build-ownership-and-verification",
)
TIME_MIGRATION_PAGES = ("docs/time-contract.md", "docs/time-busy-wait.md")
TIME_PUBLIC_HEADERS = (
    "components/time/include/crux",
    "components/thread/include/crux",
)


def citations(text, cited):
    """Return (first, last) for each `cited:first[-last]` in the text."""
    pattern = re.compile(re.escape(cited) + r":(\d+)(?:-(\d+))?\b")
    return [(int(m.group(1)), int(m.group(2) or m.group(1))) for m in pattern.finditer(text)]


class ComponentCitationTest(unittest.TestCase):
    def test_each_citation_covers_the_cited_code(self):
        problems = []
        for page, cited_files in CITATIONS.items():
            text = (ROOT / page).read_text(encoding="utf-8")
            for cited, expected in cited_files.items():
                lines = (ROOT / cited).read_text(encoding="utf-8").splitlines()
                found = citations(text, cited)
                if not found:
                    problems.append(f"{page}: no citation of {cited}")
                for first, last in found:
                    span = "\n".join(lines[first - 1:last])
                    if last > len(lines) or not any(token in span for token in expected):
                        problems.append(
                            f"{page}: {cited}:{first}-{last} holds none of {expected}")
        self.assertEqual([], problems, "\n" + "\n".join(problems))

    def test_time_design_links_the_migration_tables(self):
        text = (ROOT / TIME_DESIGN).read_text(encoding="utf-8")
        for link in TIME_MIGRATION_LINKS:
            self.assertIn(f"]({link})", text)

    def test_every_design_name_outside_the_headers_has_a_current_name(self):
        design = (ROOT / TIME_DESIGN).read_text(encoding="utf-8")
        headers = "".join(
            path.read_text(encoding="utf-8")
            for folder in TIME_PUBLIC_HEADERS
            for path in sorted((ROOT / folder).glob("*.h")))
        tables = "".join((ROOT / page).read_text(encoding="utf-8") for page in TIME_MIGRATION_PAGES)
        names = sorted(set(re.findall(r"\bcrux_[a-z0-9_]+\b", design)))
        unmapped = [name for name in names
                    if not re.search(rf"\b{name}\b", headers)
                    and not re.search(rf"`{name}[`(]", tables)]
        self.assertEqual([], unmapped)

    def test_citations_finds_ranges_and_single_lines(self):
        text = "see `a/b.c:3-5` and `a/b.c:9`, not `a/b.cc:1`"
        self.assertEqual([(3, 5), (9, 9)], citations(text, "a/b.c"))


if __name__ == "__main__":
    unittest.main()
