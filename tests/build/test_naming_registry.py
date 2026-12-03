# SPDX-License-Identifier: Apache-2.0
"""The naming registry records the naming rules and names of ADR-0032 (N9).

ADR-0032 N9: the rules N1 to N9 and the registered names live in docs/naming-registry.md, and
CONTRIBUTING.md points to them in one line.
"""

import pathlib
import re
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
REGISTRY = REPO / "docs" / "naming-registry.md"
CONTRIBUTING = REPO / "CONTRIBUTING.md"
ADR = "decisions/0032-one-repository-for-crux-and-its-framework.md"


def section(text, heading):
    match = re.search(rf"^## {re.escape(heading)}\n(.*?)(?=^## |\Z)", text, re.M | re.S)
    return match.group(1) if match else None


class Rules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = REGISTRY.read_text(encoding="utf-8")
        cls.rules = section(cls.text, "Rules for Crux names")

    def test_the_rules_section_exists_and_links_the_decision(self):
        self.assertIsNotNone(self.rules, "docs/naming-registry.md has no section 'Rules for Crux names'")
        self.assertIn(ADR, self.rules)

    def test_each_rule_is_recorded_once(self):
        for code in ("N1", "N2", "N3", "N4", "N5", "N6", "N7", "N8", "N9"):
            with self.subTest(code=code):
                self.assertEqual(len(re.findall(rf"^\| {code} \|", self.rules, re.M)), 1)

    def test_the_rules_keep_their_limits(self):
        for fact in ("31 characters", "40 characters", "crux_app_context_t *", "crux_framework_start()",
                     "`CONFIG_CRUX_FRAMEWORK`", "`crux::framework`"):
            with self.subTest(fact=fact):
                self.assertIn(fact, self.rules)


class RegisteredNames(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = REGISTRY.read_text(encoding="utf-8")
        cls.areas = section(cls.text, "Registered area words")
        cls.exceptions = section(cls.text, "Registered exceptions")

    def test_the_framework_areas_are_registered(self):
        self.assertIsNotNone(self.areas, "docs/naming-registry.md has no section 'Registered area words'")
        self.assertRegex(self.areas, r"(?m)^\| `framework` \|")
        self.assertRegex(self.areas, r"(?m)^\| `app` \|")

    def test_the_exceptions_are_registered(self):
        self.assertIsNotNone(self.exceptions, "docs/naming-registry.md has no section 'Registered exceptions'")
        for name in ("CRUX_WEB_MANAGEMENT_API_H", "CRUX_WEB_SESSION_API_H", "consumer_poc.periodic",
                     "CRUX_APP_EXTENSION"):
            with self.subTest(name=name):
                self.assertIn(f"`{name}`", self.exceptions)

    def test_the_fwk_tag_stays_retired(self):
        self.assertRegex(self.text, r"(?m)^\| `fwk` \| `wonny-labs/crux-controller` \| Retired")


class ContributingPointer(unittest.TestCase):
    def test_one_line_points_to_the_rules(self):
        lines = [line for line in CONTRIBUTING.read_text(encoding="utf-8").splitlines()
                 if "docs/naming-registry.md#rules-for-crux-names" in line]
        self.assertEqual(len(lines), 1)


if __name__ == "__main__":
    unittest.main()
