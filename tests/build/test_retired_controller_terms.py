# SPDX-License-Identifier: Apache-2.0
"""Live files carry no name of the former framework project or of its removed reference sample.

The framework was a separate repository with "controller" in its name, and the reference sample
samples/controller has been removed. Their names left the public interface with ADR-0032; this test
keeps the rest out of live documents, code, tests, scripts and CI configuration. "Controller" stays
where it is a domain term: a hardware block (an I2C controller), a product category, the web
AbortController and the FlexSPI field controller_misc_option.

Left out of the scan: records that keep names as they were written (evidence, history, decisions,
research, plans), the S2 board profile and its external names, the old script names that stay as
aliases until they are removed, and the files that spell the old names on purpose.
"""

import pathlib
import re
import subprocess
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]

RECORDS = ("docs/evidence/", "docs/history/", "docs/baseline.md", "docs/decisions/", "docs/research/",
           "docs/plans/")
# The S2 profile matches the lines of an image built outside this repository, and frozen tool hashes
# bind its tool files, so its names stay until the profile is removed or renamed.
S2_PROFILE = ("tests/build/fixtures/s2-controller/", "tests/target/s2_image.py", "tests/target/prepare_m5_network.py",
              "tests/build/test_m5_s2_image.py", "tests/build/test_m5_s2_profile.py")
# Old script names that downstream callers may still use; each only runs its new name.
ALIASES = ("scripts/test-controller.sh", "scripts/test-controller-probe.sh", "scripts/test-controller-probe-rt1170.sh",
           "scripts/test-controller-integration.sh")
# Files that spell the old names on purpose: this test, the test of the aliases and removed paths,
# the rename tool with its map (old column) and fixtures, the tests that assert an old name is absent
# or left alone, and the coverage tool, which still classifies the paths of older trees.
ON_PURPOSE = ("tests/build/test_retired_controller_terms.py", "tests/build/test_removed_samples.py",
              "scripts/framework/migrate_names.py", "scripts/framework/rename-map.tsv",
              "tests/framework/tooling/test_migrate_names.py", "tests/framework/tooling/fixtures/migrate_names/",
              "tests/framework/tooling/test_docs.py", "tests/framework/tooling/test_framework_names.py",
              "scripts/measure-tidy-coverage.py")
LEFT_OUT = RECORDS + S2_PROFILE + ALIASES + ON_PURPOSE

# The old forms: the former project, its state names, the removed sample, its tests, scripts, build
# folders, Twister ids and CI names. The lowercase project prefix is case-sensitive, because the S2
# profile's CONFIG_CRUX_CONTROLLER_* lines are external names (see S2_PROFILE).
OLD_TERM = re.compile(r"""(?ix)
    controller[ _-]framework
  | controller_state
  | crux_framework_controller_
  | crux_framework_status_controller
  | tests/controller
  | test-controller
  | crux\.controller\.
  | reference[ -]controller
  | integrated[ -]controller
  | controller[ -]probe
  | controller\ state=
  | controller-(?:normal|missing-rtc|probe|network|mdio|deferred|native|integrated|inputs|evkb)
  | (?:twister|zephyr)-controller
  | controller(?:scenario|consumer|test|schedule)\b
  | (?-i:crux_controller)\b
  | (?-i:crux_controller_)
  | controller_(?:system|main|scenario|test|probe|network|integrated|health)
  | vnd,controller
""")

PATH_ROOTS = ("framework/", "tests/", "scripts/", "docs/framework/")


def live_files():
    names = subprocess.run(["git", "-C", str(REPO), "ls-files", "-z"], check=True,
                           capture_output=True).stdout.decode().split("\0")
    return [name for name in names if name and not name.startswith(LEFT_OUT)
            and (REPO / name).is_file() and not (REPO / name).is_symlink()]


class RetiredControllerTerms(unittest.TestCase):
    def test_no_live_file_uses_an_old_term(self):
        found = []
        for name in live_files():
            text = (REPO / name).read_text(encoding="utf-8", errors="replace")
            found += [f"{name}: {hit}" for hit in sorted({m.group(0) for m in OLD_TERM.finditer(text)})]
        self.assertEqual([], found)

    def test_no_live_path_carries_the_old_name(self):
        self.assertEqual([], [name for name in live_files()
                              if name.startswith(PATH_ROOTS) and "controller" in name.lower()])

    def test_the_rename_map_gives_no_new_name_with_the_old_word(self):
        rows = (REPO / "scripts/framework/rename-map.tsv").read_text(encoding="utf-8").splitlines()
        new = [cells[2] for cells in (row.split("\t") for row in rows if row and not row.startswith("#"))
               if len(cells) > 2]
        self.assertEqual([], [name for name in new if "controller" in name.lower()])

    def test_the_scan_finds_the_old_forms(self):
        text = ("The controller framework sets controller_state. crux_framework_controller_inputs_t, "
                "CRUX_FRAMEWORK_CONTROLLER_STARTING, crux_framework_status_controller, tests/controller_probe, "
                "scripts/test-controller.sh, crux.controller.network, the reference controller, "
                "controller state=operational, build/zephyr/controller-normal, zephyr-controller, "
                "Messaging.ControllerConsumer, crux_controller_tests, controller_system_t, vnd,controller-fault-gpio\n")
        self.assertEqual(["controller framework", "controller_state", "crux_framework_controller_",
                          "CRUX_FRAMEWORK_CONTROLLER_", "crux_framework_status_controller", "tests/controller",
                          "test-controller", "crux.controller.", "reference controller", "controller state=",
                          "controller-normal", "zephyr-controller", "ControllerConsumer", "crux_controller_",
                          "controller_system", "vnd,controller"],
                         [m.group(0) for m in OLD_TERM.finditer(text)])

    def test_the_scan_leaves_domain_terms_alone(self):
        text = ("An I2C controller, the SD host controller, new AbortController(), controller_misc_option, "
                "firmware products such as controllers, CONFIG_CRUX_CONTROLLER_S2=y, s2-controller-physical\n")
        self.assertEqual([], [m.group(0) for m in OLD_TERM.finditer(text)])


if __name__ == "__main__":
    unittest.main()
