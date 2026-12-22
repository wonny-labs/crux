#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The log lines of the flash-disk driver and the product driver template follow the message rules.

docs/terms-names-and-messages.md, "Log and console messages", asks for one short line per event,
the subject first, each value as key=value, and a negative errno as err=<number>. The template is
copied by new products, so its lines are the example they start from.
"""
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
SOURCES = (
    REPO / "zephyr/drivers/flash/flash_disk.c",
    REPO / "templates/product/drivers/sensor/example_temp/example_temp.c",
)

# A LOG_* call: the level, the format string (kept on one source line) and the arguments up to the
# closing parenthesis of the call. The sources have no parenthesis inside a string argument.
CALL = re.compile(r'LOG_(ERR|WRN|INF|DBG)\(\s*"((?:[^"\\]|\\.)*)"([^;]*)\);')
CONVERSION = re.compile(r"%[-+ #0-9.]*(?:ll|l|z|h|hh)?[diuxXsp]")
KEY_VALUE = re.compile(r"(?:^|\s)[a-z][a-z0-9_]{0,31}=(?:0x)?$")
ERROR_ARGUMENT = re.compile(r"\b(?:rc|ret|err|\w+_rc)\b")


def calls(path):
    return CALL.findall(path.read_text())


class DriverLogMessageTest(unittest.TestCase):
    def test_every_source_has_log_lines_to_check(self):
        for path in SOURCES:
            with self.subTest(path=path.name):
                self.assertTrue(calls(path))

    def test_every_value_is_written_as_key_equals_value(self):
        for path in SOURCES:
            for _, text, _ in calls(path):
                for match in CONVERSION.finditer(text):
                    with self.subTest(path=path.name, line=text):
                        self.assertRegex(text[:match.start()], KEY_VALUE)

    def test_an_error_code_is_written_as_err(self):
        for path in SOURCES:
            for _, text, arguments in calls(path):
                if ERROR_ARGUMENT.search(arguments):
                    with self.subTest(path=path.name, line=text):
                        self.assertRegex(text, r"(?:^|\s)err=%d(?:\s|$)")
                        self.assertNotRegex(text, r"\(%d\)|: %d")

    def test_a_line_starts_with_its_subject_and_ends_without_a_full_stop_or_newline(self):
        for path in SOURCES:
            for _, text, _ in calls(path):
                with self.subTest(path=path.name, line=text):
                    self.assertRegex(text, r"^(?:[a-z]|[A-Z0-9]{2,}\b)")
                    self.assertFalse(text.endswith("."))
                    self.assertNotIn("\\n", text)


if __name__ == "__main__":
    unittest.main()
