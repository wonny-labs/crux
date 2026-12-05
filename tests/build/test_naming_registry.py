# SPDX-License-Identifier: Apache-2.0
"""The naming registry records the naming rules and names of ADR-0032 (N9).

ADR-0032 N9: the rules N1 to N9 and the registered names live in docs/naming-registry.md, and
CONTRIBUTING.md points to them in one line.
"""

import pathlib
import re
import subprocess
import sys
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "scripts" / "framework"))

import check_retired_prefix  # noqa: E402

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


SOURCE_SUFFIXES = (".c", ".h", ".cpp", ".hpp", ".cmake", ".conf", ".overlay", ".ld", ".yaml", ".yml", ".toml",
                   ".json", ".py", ".sh", ".js", ".html")
SHORT_FORM_NAME = re.compile(r"(?i)(?<![A-Za-z0-9_])(?:config_)?(crux_[a-z0-9_]*?(?:mgmt|supv)[a-z0-9_]*)")


def tracked_sources():
    """Tracked source, build and script files outside docs/ and outside the files that keep the
    retired framework names on purpose (the rename tool and its test, as check_retired_prefix.py
    leaves them out)."""
    names = subprocess.run(["git", "-C", str(REPO), "ls-files", "-z"], check=True,
                           capture_output=True).stdout.decode().split("\0")
    for name in names:
        base = name.rsplit("/", 1)[-1]
        if not name or name.startswith(("docs/",) + check_retired_prefix.LEFT_OUT):
            continue
        if base.endswith(SOURCE_SUFFIXES) or base == "CMakeLists.txt" or base.startswith("Kconfig"):
            path = REPO / name
            if path.is_file():
                yield name, path


class ShortForms(unittest.TestCase):
    """N2: a short form is allowed only where it is registered, so one concept keeps one spelling."""

    @classmethod
    def setUpClass(cls):
        cls.table = section(REGISTRY.read_text(encoding="utf-8"), "Registered short forms")

    def rows(self):
        self.assertIsNotNone(self.table, "docs/naming-registry.md has no section 'Registered short forms'")
        return {cells[0].strip("` "): cells for cells in
                ([c.strip() for c in line.strip("|").split("|")] for line in self.table.splitlines()
                 if line.startswith("| `"))}

    def test_mgmt_and_supv_are_registered_with_their_full_words(self):
        rows = self.rows()
        self.assertEqual("management", rows["mgmt"][1])
        self.assertEqual("supervisor", rows["supv"][1])

    def test_the_rows_give_the_length_limit_as_a_reason(self):
        rows = self.rows()
        for form in ("mgmt", "supv"):
            with self.subTest(form=form):
                self.assertIn("40 characters", rows[form][3])

    def test_every_crux_name_with_a_short_form_is_registered(self):
        prefixes, exact = [], set()
        for cells in self.rows().values():
            for name in re.findall(r"`((?:CONFIG_)?(?:crux|CRUX)_[A-Za-z0-9_]*\*?)`", cells[2]):
                name = re.sub(r"^config_", "", name.lower())
                if name.endswith("*"):
                    prefixes.append(name[:-1])
                else:
                    exact.add(name)
        unregistered = set()
        for relative, path in tracked_sources():
            text = path.read_text(encoding="utf-8", errors="replace")
            for match in SHORT_FORM_NAME.finditer(text):
                name = match.group(1).lower()
                if name not in exact and not name.startswith(tuple(prefixes)):
                    unregistered.add(f"{relative}: {match.group(1)}")
        self.assertEqual(set(), unregistered)


# N7: the integration probe's symbols carry no milestone name. A name counts alone or after CONFIG_
# (as in test_framework_names.py), so the lookbehind replaces \b, which does not match after "_".
# Records that keep the names as they were written stay out of the scan.
MILESTONE_PROBE_NAME = re.compile(r"(?:(?<![A-Za-z0-9_])|(?<=CONFIG_))CRUX_(?:M3(?:_\w*)?|CONTROLLER_M3)\b")
HISTORY = ("docs/evidence/", "docs/baseline.md", "docs/implementation-status.md", "docs/plans/", "docs/decisions/",
           "docs/framework/changelog.md")
# The same rule for the probe's private C, CMake and Python names and its tool file names.
LOWERCASE_MILESTONE_NAME = re.compile(r"(?<![A-Za-z0-9_])crux_m3_\w+")
MILESTONE_FILE_NAME = re.compile(r"(?:^|_)m3(?:_|\.)")
# The pinned Zephyr patch defines these two. Renaming them changes PATCHED_SHA256 in the protected
# scripts/prepare-nxp-mdio.py, so they wait for an approved change of that script.
PATCH_OWNED_NAMES = {"crux_m3_mdio_failure", "crux_m3_mdio_failure_get"}


def live_files():
    names = subprocess.run(["git", "-C", str(REPO), "ls-files", "-z"], check=True,
                           capture_output=True).stdout.decode().split("\0")
    return [name for name in names if name and not name.startswith(HISTORY)
            and (REPO / name).is_file() and not (REPO / name).is_symlink()]


class IntegrationProbeNames(unittest.TestCase):
    def test_no_tracked_file_uses_a_milestone_probe_name(self):
        found = []
        for name in live_files():
            text = (REPO / name).read_text(encoding="utf-8", errors="replace")
            found += [f"{name}: {hit}" for hit in sorted(set(MILESTONE_PROBE_NAME.findall(text)))]
        self.assertEqual([], found)

    def test_the_scan_finds_the_old_names_in_every_form(self):
        old = "CRUX_" + "M3"
        text = (f"CONFIG_{old}_TEST_COMMANDS=y\n#ifdef CONFIG_CRUX_CONTROLLER_{old[5:]}\n"
                f"{old}_SOURCE -DCONFIG_{old}_DEFERRED_OUTPUT=1 `CRUX_CONTROLLER_{old[5:]}` `{old}_*` {old}\n")
        self.assertEqual([f"{old}_TEST_COMMANDS", f"CRUX_CONTROLLER_{old[5:]}", f"{old}_SOURCE",
                          f"{old}_DEFERRED_OUTPUT", f"CRUX_CONTROLLER_{old[5:]}", f"{old}_", old],
                         MILESTONE_PROBE_NAME.findall(text))

    def test_the_scan_leaves_the_new_and_other_names_alone(self):
        text = "CONFIG_CRUX_INTEGRATION_PROBE_TEST_COMMANDS CRUX_M30 MY_CRUX_M3_X CRUX_CONTROLLER_M35\n"
        self.assertEqual([], MILESTONE_PROBE_NAME.findall(text))

    def test_no_tracked_file_uses_a_lowercase_milestone_probe_name(self):
        found = []
        for name in live_files():
            text = (REPO / name).read_text(encoding="utf-8", errors="replace")
            found += [f"{name}: {hit}" for hit in sorted(set(LOWERCASE_MILESTONE_NAME.findall(text)))
                      if hit not in PATCH_OWNED_NAMES]
        self.assertEqual([], found)

    def test_the_lowercase_scan_finds_milestone_names_and_leaves_others(self):
        old = "crux_" + "m3"
        text = f"{old}_deferred_start(); set({old}_source) {old}_mdio_failure crux_m30 my{old}_x\n"
        self.assertEqual([f"{old}_deferred_start", f"{old}_source", f"{old}_mdio_failure"],
                         LOWERCASE_MILESTONE_NAME.findall(text))

    def test_no_test_tool_file_name_carries_the_milestone_name(self):
        self.assertEqual([], [name for name in live_files()
                              if name.startswith("tests/") and MILESTONE_FILE_NAME.search(name.rsplit("/", 1)[-1])])

    def test_the_probe_kconfig_prompts_name_no_milestone(self):
        kconfig = (REPO / "tests/board_images/integration_probe/Kconfig").read_text(encoding="utf-8")
        self.assertEqual([], [line.strip() for line in kconfig.splitlines() if re.search(r"\bM3\b", line)])

    def test_the_probe_kconfig_uses_the_registered_prefix(self):
        kconfig = (REPO / "tests/board_images/integration_probe/Kconfig").read_text(encoding="utf-8")
        symbols = re.findall(r"(?m)^config\s+(\w+)", kconfig)
        self.assertIn("CRUX_INTEGRATION_PROBE", symbols)
        self.assertEqual([], [s for s in symbols
                              if s != "CRUX_INTEGRATION_PROBE" and not s.startswith("CRUX_INTEGRATION_PROBE_")])


class ContributingPointer(unittest.TestCase):
    def test_one_line_points_to_the_rules(self):
        lines = [line for line in CONTRIBUTING.read_text(encoding="utf-8").splitlines()
                 if "docs/naming-registry.md#rules-for-crux-names" in line]
        self.assertEqual(len(lines), 1)


if __name__ == "__main__":
    unittest.main()
