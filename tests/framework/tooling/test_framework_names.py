# SPDX-License-Identifier: Apache-2.0
"""The public names of the framework use the root crux_fwk_ (issue 140).

The framework's C names, macros, Kconfig symbols, headers and CMake names moved from the roots
controller_, CONTROLLER_, CRUX_CONTROLLER_, <controller/...> and controller:: to crux_fwk_,
CRUX_FWK_, <crux/fwk/...> and crux::framework, with no compatibility alias. These tests fail when an old
name comes back in a tracked file. The records that keep old names as they were written stay out of
the scan: CHANGELOG.md, docs/framework/findings/ and docs/framework/history/. So do the names that are not the
framework's: the Zephyr module name crux-controller (and with it ZEPHYR_CRUX_CONTROLLER_MODULE),
Crux's test image symbol CRUX_CONTROLLER_M3, and the Kconfig symbols of removed options that tests
and notes name as history.
"""

import pathlib
import re
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import framework_trees  # noqa: E402

# Files that keep old names on purpose: records, and this file, which spells the old roots.
KEPT = ("docs/framework/changelog.md", "docs/framework/findings/", "docs/framework/history/", "tests/framework/tooling/test_framework_names.py")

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
    # The framework's paths only; Crux's own files have Crux's naming checks.
    out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "--", *framework_trees.pathspecs(ROOT)],
                         check=True, capture_output=True)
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


# C99 and C11 guarantee 31 significant initial characters for an external identifier (MISRA C:2012
# Rule 5.1, Zephyr coding guideline rule 28: external identifiers are distinct). The framework keeps
# every external name distinct in its first 31 characters and no longer than 40.
SIGNIFICANT = 31
LONGEST = 40
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'", re.S)
CALL = re.compile(r"\b([A-Za-z_]\w*)\s*\(")


def file_scope_functions(text):
    """The functions that C text declares or defines at file scope without static, in order."""
    code = COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)
    code = re.sub(r"(?m)^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", lambda m: re.sub(r"[^\n]", " ", m.group(0)), code)
    names = []
    depth = 0
    start = 0
    paren = 0
    for index, char in enumerate(code):
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            start = index + 1
        elif char == ";" and depth == 0:
            start = index + 1
        elif char == "(" and depth == 0:
            if paren == 0:
                match = re.search(r"([A-Za-z_]\w*)\s*$", code[start:index])
                head = code[start:index]
                if (match and not re.search(r"\b(static|typedef)\b|=", head)
                        and re.search(r"[\w*]\s+\**\s*" + match.group(1) + r"\s*$|^\s*" + match.group(1), head)
                        and len(head.split()) >= 2):
                    names.append(match.group(1))
            paren += 1
        elif char == ")" and depth == 0:
            paren -= 1
    return names


def external_functions():
    out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "--", "framework"],
                         check=True, capture_output=True)
    found = set()
    for name in (n.decode() for n in out.stdout.split(b"\0") if n):
        if name.endswith((".c", ".h")) and (ROOT / name).is_file():
            found.update(file_scope_functions((ROOT / name).read_text()))
    return found


def not_distinct(names, significant=SIGNIFICANT):
    groups = {}
    for name in names:
        groups.setdefault(name[:significant], []).append(name)
    return sorted(sorted(group) for group in groups.values() if len(group) > 1)


class OldNamesAreGone(unittest.TestCase):
    def test_no_tracked_file_uses_an_old_framework_name(self):
        found = [f"{name}: {hit}" for name, text in tracked_text_files() for hit in old_names(text)]
        self.assertEqual([], found)

    def test_the_interface_headers_are_under_crux_fwk(self):
        self.assertFalse((ROOT / "framework" / "include" / "controller").exists())
        for header in ("framework.h", "framework_management.h", "framework_test.h", "version.h"):
            self.assertTrue((ROOT / "framework" / "include" / "crux" / "fwk" / header).is_file(), header)

    def test_the_module_defines_the_new_kconfig_symbol(self):
        kconfig = (ROOT / "framework" / "Kconfig").read_text()
        self.assertRegex(kconfig, r"(?m)^menuconfig CRUX_FRAMEWORK$")

    def test_every_kconfig_symbol_of_the_module_has_a_registered_form(self):
        # The Crux naming registry: the enabling symbol is CRUX_<TAG>, every other symbol CRUX_<TAG>_...
        symbols = re.findall(r"(?m)^\s*(?:menu)?config\s+(\w+)", (ROOT / "framework" / "Kconfig").read_text())
        self.assertIn("CRUX_FRAMEWORK", symbols)
        self.assertEqual([], [s for s in symbols if s != "CRUX_FRAMEWORK" and not s.startswith("CRUX_FWK_")])

    def test_the_module_defines_the_new_cmake_target_and_function(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        self.assertIn("add_library(crux::framework ALIAS crux_framework_api)", cmake)
        self.assertIn("function(crux_framework_image)", cmake)

    def test_the_glossary_defines_fwk(self):
        glossary = (ROOT / "docs" / "framework" / "glossary.md").read_text()
        self.assertRegex(glossary, r"(?m)^\*\*`?fwk`?\.\*\* Short for \"framework\"")


class ExternalNameLength(unittest.TestCase):
    def test_the_scan_finds_the_external_functions(self):
        names = external_functions()
        for name in ("crux_framework_start", "crux_app_channel_register", "crux_framework_boot_success_conditions",
                     "k_sys_fatal_error_handler"):
            self.assertIn(name, names)
        self.assertGreater(len(names), 150)

    def test_every_external_name_is_distinct_in_its_first_31_characters(self):
        self.assertEqual([], not_distinct(external_functions()))

    def test_every_external_name_has_the_tag(self):
        # k_sys_fatal_error_handler() is Zephyr's name, which the framework implements.
        self.assertEqual([], sorted(n for n in external_functions()
                                    if not n.startswith("crux_fwk_") and n != "k_sys_fatal_error_handler"))

    def test_no_external_name_is_longer_than_40_characters(self):
        self.assertEqual([], sorted(n for n in external_functions() if len(n) > LONGEST))

    def test_the_scan_reads_declarations_and_skips_static_calls_and_types(self):
        text = ("/* int commented(void); */\n#define MACRO(x) (x)\n"
                "int crux_framework_one(void);\nconst char *\ncrux_fwk_two(int a)\n{\n    return helper(a);\n}\n"
                "static int hidden(void) { return 0; }\nstatic void\nhidden_two(void)\n{\n}\n"
                "typedef int (*crux_framework_cb_t)(void);\nvoid crux_framework_three(int (*cb)(void), int b);\n")
        self.assertEqual(["crux_framework_one", "crux_framework_two", "crux_framework_three"], file_scope_functions(text))

    def test_two_names_with_the_same_first_31_characters_are_reported(self):
        names = ["crux_framework_app_contract_register_channel", "crux_framework_app_contract_register_status", "crux_framework_start"]
        self.assertEqual([names[:2]], not_distinct(names))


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
                "the controller framework, the controller state crux_framework_start CRUX_FRAMEWORK_OK <crux/app.h>\n")
        self.assertEqual([], old_names(text))


if __name__ == "__main__":
    unittest.main()
