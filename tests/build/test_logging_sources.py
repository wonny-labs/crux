#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The Zephyr port of Crux Logging has one log source for each tag that Crux itself writes.

components/logging/ports/zephyr/logging_zephyr.c lists Crux's own tags in CRUX_LOG_SOURCES and
prints each one as the Zephyr source crux.<area> (docs/logging-contract.md). A tag that is not in
the list still logs, under the source app.other with the tag in the text. This test keeps the list
equal to the tags passed to crux_log_write in framework/, components/ and zephyr/, so that it cannot
drift unnoticed and no line of Crux's own prints as app.other. It also keeps the name crux_logging,
which tells a reader nothing, out of the log sources.
"""
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
PORT = REPO / "components/logging/ports/zephyr/logging_zephyr.c"
CONSOLE = REPO / "components/logging/ports/zephyr/logging_console_backend.c"
EVENTS = REPO / "components/security_event/src/security_event_internal.h"
CALLERS = (REPO / "framework", REPO / "components", REPO / "zephyr")
# The logging component declares and defines crux_log_write; it writes no tag of its own.
SKIPPED = REPO / "components/logging"
SUFFIXES = {".c", ".h", ".cpp", ".hpp"}

TABLE = re.compile(r"^#define CRUX_LOG_SOURCES\(SOURCE\)(?:[^\n]*\\\n)*[^\n]*$", re.MULTILINE)
ENTRY = re.compile(r'SOURCE\("([^"]+)",\s*([A-Za-z_][A-Za-z0-9_]*)\)')
START = re.compile(r"\bcrux_log_write\s*\(")
# The level argument and the tag argument of a call that this test can read: neither holds a
# parenthesis or a comma. Any other call is reported, never skipped.
CALL = re.compile(r"crux_log_write\s*\(\s*[^,()]+,\s*([^,()]+?)\s*,")
DEFINE = re.compile(r'^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+"([^"]*)"\s*$', re.MULTILINE)
LITERAL = re.compile(r'^"([^"]*)"$')
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.DOTALL)
# Every folder with C code that can be in an image of a product.
IMAGE_CODE = (*CALLERS, REPO / "samples", REPO / "templates")


def sources():
    """The (tag, area) pairs of the port's table, in order."""
    table = TABLE.search(PORT.read_text())
    return ENTRY.findall(table.group(0)) if table else []


def caller_files():
    for folder in CALLERS:
        for path in sorted(folder.rglob("*")):
            if path.suffix in SUFFIXES and path.is_file() and SKIPPED not in path.parents:
                yield path


def calls_in(text, defines, all_defines):
    """(line, tag, argument) for each crux_log_write call in text; tag is None when not readable.

    defines are the file's own #define strings; all_defines are those of every file, one dict each.
    """
    found = []
    for start in START.finditer(text):
        line = text.count("\n", 0, start.start()) + 1
        call = CALL.match(text, start.start())
        if call is None:
            end = text.find("\n", start.start())
            found.append((line, None, text[start.start():end if end >= 0 else None].rstrip().rstrip(";")))
            continue
        argument = call.group(1)
        literal = LITERAL.match(argument)
        if literal:
            value = literal.group(1)
        elif argument in defines:
            value = defines[argument]
        else:
            # A macro from another file, such as a component's internal header, if it has one value.
            values = {names[argument] for names in all_defines if argument in names}
            value = values.pop() if len(values) == 1 else None
        found.append((line, value, argument))
    return found


def tags_written():
    """The tag of every crux_log_write call, and the calls whose tag is not a readable constant."""
    texts = {path: path.read_text(errors="replace") for path in caller_files()}
    defines = {path: dict(DEFINE.findall(text)) for path, text in texts.items()}
    tags, unreadable = {}, []
    for path, text in texts.items():
        for line, value, argument in calls_in(text, defines[path], defines.values()):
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

    def test_a_call_whose_arguments_cannot_be_read_is_reported(self):
        text = 'crux_log_write(level_of(x), LOG_TAG, text);\ncrux_log_write(CRUX_LOG_INFO, pick(a, b), t);\n'
        self.assertEqual([(1, None, "crux_log_write(level_of(x), LOG_TAG, text)"),
                          (2, None, "crux_log_write(CRUX_LOG_INFO, pick(a, b), t)")],
                         calls_in(text, {"LOG_TAG": "x"}, []))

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

    def test_the_console_backend_names_the_source_of_the_events(self):
        """It keeps their lines for a session, and finds them by the source that their tag prints as."""
        source = dict(DEFINE.findall(CONSOLE.read_text())).get("SESSION_ONLY_SOURCE")
        tag = dict(DEFINE.findall(EVENTS.read_text())).get("SECURITY_EVENT_LOG_TAG")
        self.assertIsNotNone(source)
        self.assertEqual({tag: f"crux.{area}" for listed, area in sources() if listed == tag},
                         {tag: source})


class UndeclaredTagTest(unittest.TestCase):
    """What a tag without a source of its own prints as. tests/logging/zephyr runs it on native_sim."""

    def test_it_prints_under_app_other_with_the_tag_in_the_text(self):
        port = COMMENT.sub("", PORT.read_text())
        # The empty tag, which crux_log_write() refuses: no tag finds this record, so "other" stays in the text too.
        self.assertIn('CRUX_LOG_SOURCE_RECORD(crux_log_source_other, "", app, other);', port)
        for level in ("ERR", "WRN", "INF", "DBG"):
            with self.subTest(level=level):
                self.assertIn(f'LOG_INST_{level}(crux_log_source_other.instance, "%s: %s", tag, text);', port)

    def test_no_code_of_an_image_names_a_source_crux_logging(self):
        """A source gets its name from a C token or string, so neither may be in the code. CMake targets may."""
        named = [path.relative_to(REPO).as_posix()
                 for folder in IMAGE_CODE for path in sorted(folder.rglob("*"))
                 if path.suffix in SUFFIXES and path.is_file()
                 and re.search(r"\bcrux_logging\b", COMMENT.sub("", path.read_text(errors="replace")))]
        self.assertEqual([], named)


class QueueBuild(unittest.TestCase):
    def test_the_log_queue_is_built_once_for_its_three_users(self):
        """The console's backend, the file log and remote syslog can share an image; its link refuses two copies."""
        builders = [path.relative_to(REPO).as_posix()
                    for folder in (REPO / "components", REPO / "zephyr")
                    for path in sorted(folder.rglob("CMakeLists.txt"))
                    if "logging_console_queue.c" in path.read_text()]
        self.assertEqual(builders, ["zephyr/CMakeLists.txt"])


if __name__ == "__main__":
    unittest.main()
