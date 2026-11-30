# SPDX-License-Identifier: Apache-2.0
"""The public names of the framework use the root crux_fwk_ (issue 140).

The framework's C names, macros, Kconfig symbols, headers and CMake names moved from the roots
controller_, CONTROLLER_, CRUX_CONTROLLER_, <controller/...> and controller:: to crux_fwk_,
CRUX_FWK_, <crux/fwk/...> and crux::fwk, with no compatibility alias. These tests fail when an old
name comes back in a tracked file. The records that keep old names as they were written stay out of
the scan: CHANGELOG.md, docs/findings/ and docs/history/. So do the names that are not the
framework's: the Zephyr module name crux-controller (and with it ZEPHYR_CRUX_CONTROLLER_MODULE),
Crux's test image symbol CRUX_CONTROLLER_M3, and the Kconfig symbols of removed options that tests
and notes name as history.
"""

import pathlib
import re
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]

# Files that keep old names on purpose: records, and this file, which spells the old roots.
KEPT = ("CHANGELOG.md", "docs/findings/", "docs/history/", "tests/tooling/test_framework_names.py")

OLD_NAMES = re.compile(
    r"\bcontroller_(?:framework|app)_\w*"
    r"|\bcontroller::framework\b"
    r"|\bCONTROLLER_(?:FRAMEWORK|APP|VERSION)_\w*"
    r"|(?<![A-Za-z0-9_])(?:CONFIG_)?CRUX_CONTROLLER_(?!M3\b|WORKLOAD\b|MANAGEMENT\b|S1\b|S4\b|SYSTEM\b)\w*"
    r"|(?<=CONFIG_)CRUX_CONTROLLER_(?!M3\b|WORKLOAD\b|MANAGEMENT\b|S1\b|S4\b|SYSTEM\b)\w*"
    r"|(?<![\w/.-])controller/\w+\.h\b"
    r"|\binclude/controller\b"
    r"|\bcontroller\.framework\.native_sim\b"
    r"|\"controller\.(?:state|application|safe_mode|boot_counter|boot|watchdog|last_fault|stack_min"
    r"|health|certificate|factory_reset|time_step)"
)


def tracked_text_files():
    out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z"], check=True, capture_output=True)
    for name in sorted(n.decode() for n in out.stdout.split(b"\0") if n):
        path = ROOT / name
        if name.startswith(KEPT) or not path.is_file() or path.is_symlink():
            continue
        try:
            yield name, path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue


def old_names(text):
    return [match.group(0) for match in OLD_NAMES.finditer(text)]


class OldNamesAreGone(unittest.TestCase):
    def test_no_tracked_file_uses_an_old_framework_name(self):
        found = [f"{name}: {hit}" for name, text in tracked_text_files() for hit in old_names(text)]
        self.assertEqual([], found)

    def test_the_interface_headers_are_under_crux_fwk(self):
        self.assertFalse((ROOT / "include" / "controller").exists())
        for header in ("framework.h", "framework_management.h", "framework_test.h", "version.h"):
            self.assertTrue((ROOT / "include" / "crux" / "fwk" / header).is_file(), header)

    def test_the_module_defines_the_new_kconfig_symbol(self):
        kconfig = (ROOT / "zephyr" / "Kconfig").read_text()
        self.assertRegex(kconfig, r"(?m)^menuconfig CRUX_FWK$")

    def test_the_module_defines_the_new_cmake_target_and_function(self):
        cmake = (ROOT / "zephyr" / "CMakeLists.txt").read_text()
        self.assertIn("add_library(crux::fwk ALIAS crux_fwk_api)", cmake)
        self.assertIn("function(crux_fwk_image)", cmake)

    def test_the_glossary_defines_fwk(self):
        glossary = (ROOT / "docs" / "glossary.md").read_text()
        self.assertRegex(glossary, r"(?m)^\*\*`?fwk`?\.\*\* Short for \"framework\"")


class Scanner(unittest.TestCase):
    """What the scan reports and leaves alone."""

    def test_old_names_are_found(self):
        text = ("controller_framework_start(&app); controller_app_t a; #include <controller/framework.h>\n"
                "CONFIG_CRUX_CONTROLLER_FRAMEWORK=y -DCONFIG_CRUX_CONTROLLER_TIME_SERVER CONTROLLER_APP_OK\n"
                "target_link_libraries(app PRIVATE controller::framework) include/controller\n"
                "controller.framework.native_sim.base \"controller.state\"\n")
        self.assertEqual(
            ["controller_framework_start", "controller_app_t", "controller/framework.h",
             "CONFIG_CRUX_CONTROLLER_FRAMEWORK", "CRUX_CONTROLLER_TIME_SERVER", "CONTROLLER_APP_OK",
             "controller::framework", "include/controller", "controller.framework.native_sim",
             "\"controller.state"],
            old_names(text))

    def test_names_that_are_not_the_framework_s_are_left_alone(self):
        text = ("crux-controller ZEPHYR_CRUX_CONTROLLER_MODULE_DIR CONFIG_CRUX_CONTROLLER_M3\n"
                "CRUX_CONTROLLER_WORKLOAD wonny-labs/crux-controller/blob/main/x.md samples/controller/a.c\n"
                "the controller framework, the controller state crux_fwk_start CRUX_FWK_OK <crux/fwk/framework.h>\n")
        self.assertEqual([], old_names(text))


if __name__ == "__main__":
    unittest.main()
