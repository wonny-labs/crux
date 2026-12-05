# SPDX-License-Identifier: Apache-2.0
"""Checks of board support: the README table of supported boards, the Twister platforms and the one board-specific
dependency of tests/framework/fixture/image/Kconfig.

The board is an input of scripts/framework/build-board.sh and of the VS Code tasks (test_vscode_board.py). This file checks
that the boards a reader is told about, the platforms Twister runs and the build agree, and that the Crux symbol
named after one SoC stays in one place until Crux offers a board-neutral one.
"""

import pathlib
import re
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[3]
BOARD = "mimxrt1060_evk@B/mimxrt1062/qspi"
TESTCASES = sorted(ROOT.glob("tests/framework/*/testcase.yaml"))
# A full board target as Twister and Zephyr's hardware model name it: board, then at least the SoC.
FULL_TARGET = re.compile(r"^[A-Za-z0-9_]+(@[A-Za-z0-9_.]+)?(/[A-Za-z0-9_]+)+$")


def platforms(data, key):
    """Each scenario name -> its list under key, from the scenario or from common."""
    common = (data.get("common") or {}).get(key)
    return {name: scenario.get(key, common) for name, scenario in data["tests"].items()}


class Twister(unittest.TestCase):
    def test_there_are_scenarios(self):
        self.assertTrue(TESTCASES)

    def test_every_scenario_names_full_board_targets_and_its_integration_platforms(self):
        for path in TESTCASES:
            data = yaml.safe_load(path.read_text())
            allowed = platforms(data, "platform_allow")
            integration = platforms(data, "integration_platforms")
            for name in data["tests"]:
                with self.subTest(scenario=name):
                    self.assertTrue(allowed[name], name)
                    for target in allowed[name]:
                        self.assertRegex(target, FULL_TARGET)
                    # Twister's integration mode (--integration) runs exactly the allowed platforms.
                    self.assertEqual(allowed[name], integration[name])


class Readme(unittest.TestCase):
    # Approved behaviour change (docs plan PR2): the framework entry page folds into the documentation map, so the
    # table lives in the map's Framework section and the old page keeps the "Supported boards" heading as a pointer.
    def test_the_readme_lists_the_supported_boards_in_one_table(self):
        text = (ROOT / "docs" / "README.md").read_text()
        section = text.split("### Boards of the framework\n", 1)[1].split("\n## ", 1)[0].split("\n### ", 1)[0]
        rows = [line for line in section.splitlines() if line.startswith("| ") and "---" not in line]
        self.assertEqual(2, len(rows), rows)  # the header and one board
        self.assertIn(f"`{BOARD}`", rows[1])
        self.assertIn("SEGGER J-Link", rows[1])
        self.assertIn("(framework/board-bring-up.md)", section)
        # The short spelling that CI uses is stated once, as the same board target.
        self.assertIn("`mimxrt1060_evk@B//qspi`", section)
        self.assertIn("(framework/board-bring-up.md#other-boards)", section)

    def test_the_old_supported_boards_anchor_points_to_the_table(self):
        text = (ROOT / "docs" / "framework" / "repository-readme.md").read_text()
        section = text.split("## Supported boards\n", 1)[1].split("\n## ", 1)[0]
        self.assertIn("(../README.md#boards-of-the-framework)", section)
        self.assertNotIn("| Board |", section)

    def test_the_readme_table_is_the_only_list_of_boards(self):
        for page in ("docs/framework/tutorial.md", "docs/framework/board-bring-up.md"):
            with self.subTest(page):
                text = (ROOT / page).read_text()
                self.assertNotIn("| Board |", text)
        self.assertIn("(repository-readme.md#supported-boards)", (ROOT / "docs" / "framework" / "tutorial.md").read_text())

    def test_the_board_page_says_what_a_second_board_needs_and_gives_no_steps(self):
        text = (ROOT / "docs" / "framework" / "board-bring-up.md").read_text()
        self.assertNotIn("## Add a board", text)
        section = text.split("\n## Other boards\n", 1)[1].split("\n## ", 1)[0]
        # The board-specific files of the base image, which the script passes for every board.
        for name in ("boards/net.overlay", "boards/management.overlay", "boards/retained.overlay", "conf/base.conf"):
            self.assertIn(f"`{name}`", section, name)
        self.assertNotRegex(section, r"(?m)^\d+\. ")


class Kconfig(unittest.TestCase):
    def test_no_kconfig_file_names_a_soc_or_board_symbol(self):
        # The SoC-named FatFs dependency left with the file configuration; the RT1060 RAM disk symbol of
        # the base image is a value of its fragment (tests/framework/fixture/image/conf/base.conf), not a Kconfig dependency.
        for path in (ROOT / "tests" / "framework" / "fixture" / "image" / "Kconfig", ROOT / "framework" / "Kconfig"):
            text = path.read_text()
            self.assertNotRegex(text, r"\bCRUX_FILE_FATFS_RT1060\b", path.name)
            self.assertNotRegex(text, r"\bSOC_[A-Z0-9_]+", path.name)
            # BOARD_NATIVE_SIM gates the test-only fault injection of framework/Kconfig to the simulator.
            self.assertNotRegex(text, r"\bBOARD_(?!NATIVE_SIM\b)[A-Z0-9_]+", path.name)


if __name__ == "__main__":
    unittest.main()
