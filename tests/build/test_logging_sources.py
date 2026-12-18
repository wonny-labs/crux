#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The Zephyr port of Crux Logging has one log source for each tag that Crux itself writes.

components/logging/ports/zephyr/logging_zephyr.c lists Crux's own tags in CRUX_LOG_SOURCES and
prints each one as the Zephyr source crux.<area> (docs/logging-contract.md). A tag that is not in
the list still logs, under the crux_logging source. This test keeps the list equal to the tags
passed to crux_log_write in framework/ and components/, so that it cannot drift unnoticed.
"""
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
PORT = REPO / "components/logging/ports/zephyr/logging_zephyr.c"
CALLERS = (REPO / "framework", REPO / "components")
# The logging component declares and defines crux_log_write; it writes no tag of its own.
SKIPPED = REPO / "components/logging"
SUFFIXES = {".c", ".h", ".cpp", ".hpp"}

TABLE = re.compile(r"^#define CRUX_LOG_SOURCES\(SOURCE\)(?:[^\n]*\\\n)*[^\n]*$", re.MULTILINE)
ENTRY = re.compile(r'SOURCE\("([^"]+)",\s*([A-Za-z_][A-Za-z0-9_]*)\)')
# The level argument and the tag argument of a call. Neither holds a parenthesis or a comma.
CALL = re.compile(r"\bcrux_log_write\s*\(\s*[^,()]+,\s*([^,()]+?)\s*,")
DEFINE = re.compile(r'^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+"([^"]*)"\s*$', re.MULTILINE)
LITERAL = re.compile(r'^"([^"]*)"$')


def sources():
    """The (tag, area) pairs of the port's table, in order."""
    table = TABLE.search(PORT.read_text())
    return ENTRY.findall(table.group(0)) if table else []


def caller_files():
    for folder in CALLERS:
        for path in sorted(folder.rglob("*")):
            if path.suffix in SUFFIXES and path.is_file() and SKIPPED not in path.parents:
                yield path


def tags_written():
    """The tag of every crux_log_write call, and the calls whose tag is not a readable constant."""
    texts = {path: path.read_text(errors="replace") for path in caller_files()}
    defines = {path: dict(DEFINE.findall(text)) for path, text in texts.items()}
    tags, unreadable = {}, []
    for path, text in texts.items():
        for call in CALL.finditer(text):
            argument = call.group(1)
            literal = LITERAL.match(argument)
            if literal:
                value = literal.group(1)
            elif argument in defines[path]:
                value = defines[path][argument]
            else:
                # A macro from another file, such as a component's internal header, if it has one value.
                values = {found[argument] for found in defines.values() if argument in found}
                value = values.pop() if len(values) == 1 else None
            line = text.count("\n", 0, call.start()) + 1
            where = f"{path.relative_to(REPO)}:{line}"
            if value is None:
                unreadable.append(f"{where} ({argument})")
            else:
                tags.setdefault(value, []).append(where)
    return tags, unreadable


class LoggingSourcesTest(unittest.TestCase):
    maxDiff = None

    def test_the_port_lists_its_sources(self):
        self.assertTrue(sources(), f"{PORT.relative_to(REPO)} has no CRUX_LOG_SOURCES table")

    def test_every_tag_crux_writes_has_a_source(self):
        tags, unreadable = tags_written()
        self.assertEqual([], unreadable,
                         "pass the tag as a string literal or a #define with one value")
        listed = {tag for tag, _ in sources()}
        missing = {tag: places for tag, places in tags.items() if tag not in listed}
        self.assertEqual({}, missing, "add these tags to CRUX_LOG_SOURCES")

    def test_every_source_is_used(self):
        tags, _ = tags_written()
        unused = [tag for tag, _ in sources() if tag not in tags]
        self.assertEqual([], unused, "remove these tags from CRUX_LOG_SOURCES")

    def test_a_source_prints_as_crux_dot_area(self):
        areas = [area for _, area in sources()]
        self.assertEqual(len(areas), len(set(areas)), "an area is listed twice")
        for tag, area in sources():
            with self.subTest(tag=tag):
                expected = tag if tag.startswith("crux.") else f"crux.{tag}"
                self.assertEqual(expected, f"crux.{area}")


if __name__ == "__main__":
    unittest.main()
