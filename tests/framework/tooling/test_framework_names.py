# SPDX-License-Identifier: Apache-2.0
"""The names of the framework use the Crux area words framework and app.

The framework's C names, macros, Kconfig symbols, headers and CMake names first moved from the roots
controller_, CONTROLLER_, CRUX_CONTROLLER_, <controller/...> and controller:: (issue 140) and then,
in Crux, to crux_framework_ and crux_app_, CRUX_FRAMEWORK_ and CRUX_APP_, <crux/framework.h>,
<crux/app.h> and crux::framework (owner decision of 2026-12-01), with no compatibility alias. A
public function is crux_app_ if and only if its first parameter is crux_app_context_t *; the other
names, internal ones included, are crux_framework_. These tests fail when an old controller name
comes back in a tracked file (scripts/framework/check_retired_prefix.py, check B-4, covers the
crux-controller prefix). The records that keep old names as they were written stay out of
the scan: CHANGELOG.md. So do the names that are not the
framework's: the Zephyr module name crux-controller (and with it ZEPHYR_CRUX_CONTROLLER_MODULE)
and the Kconfig symbols of removed options that tests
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
KEPT = ("docs/framework/changelog.md", "tests/framework/tooling/test_framework_names.py")

OLD_NAMES = re.compile(
    r"\bcontroller_(?:framework|app)_\w*"
    r"|\bcontroller::framework\b"
    r"|\bCONTROLLER_(?:FRAMEWORK|APP|VERSION)_\w*"
    r"|(?<![A-Za-z0-9_])(?:CONFIG_)?CRUX_CONTROLLER_(?!WORKLOAD\b|MANAGEMENT\b|S1\b|S4\b|SYSTEM\b)\w*"
    r"|(?<=CONFIG_)CRUX_CONTROLLER_(?!WORKLOAD\b|MANAGEMENT\b|S1\b|S4\b|SYSTEM\b)\w*"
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

    def test_the_interface_headers_are_in_the_crux_include_root(self):
        include = ROOT / "framework" / "include"
        self.assertFalse((include / "controller").exists())
        self.assertEqual(["app.h", "app_management.h", "framework.h"],
                         sorted(p.name for p in (include / "crux").iterdir()))

    def test_the_test_header_is_outside_the_public_include_root(self):
        self.assertTrue((ROOT / "framework" / "test" / "include" / "crux" / "framework_test.h").is_file())
        self.assertFalse((ROOT / "framework" / "include" / "crux" / "framework_test.h").exists())

    def test_only_a_fault_injection_build_gets_the_test_header_directory(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        uses = [m.start() for m in re.finditer(r"framework/test/include", cmake)]
        self.assertEqual(1, len(uses), "framework/test/include is given once")
        block = re.search(r"if\(CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION\)(.*?)endif\(\)", cmake, re.S)
        self.assertIsNotNone(block)
        self.assertIn("framework/test/include", block.group(1))

    def test_the_framework_has_no_version_header_of_its_own(self):
        self.assertEqual([], sorted(p.name for p in (ROOT / "framework").rglob("version.h")))

    def test_the_module_defines_the_new_kconfig_symbol(self):
        kconfig = (ROOT / "framework" / "Kconfig").read_text()
        self.assertRegex(kconfig, r"(?m)^menuconfig CRUX_FRAMEWORK$")

    def test_every_kconfig_symbol_of_the_module_has_a_registered_form(self):
        # The Crux naming registry: the enabling symbol is CRUX_<TAG>, every other symbol CRUX_<TAG>_...
        symbols = re.findall(r"(?m)^\s*(?:menu)?config\s+(\w+)", (ROOT / "framework" / "Kconfig").read_text())
        self.assertIn("CRUX_FRAMEWORK", symbols)
        self.assertEqual([], [s for s in symbols if s != "CRUX_FRAMEWORK" and not s.startswith("CRUX_FRAMEWORK_")])

    def test_the_module_defines_the_new_cmake_target_and_function(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        self.assertIn("add_library(crux::framework ALIAS crux_framework_api)", cmake)
        self.assertIn("function(crux_framework_image)", cmake)

    def test_every_service_of_the_prerequisite_check_names_its_kconfig_symbols(self):
        # framework/CMakeLists.txt builds CONFIG_CRUX_FRAMEWORK_<kind>_<service> from the list, so a
        # service word that no Kconfig symbol uses would skip the check without a sign.
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        block = re.search(r"set\(crux_framework_services\n(.*?)\"\)\n", cmake, re.S).group(1)
        services = re.findall(r'"(\w+):', block)
        self.assertGreater(len(services), 5)
        symbols = set(re.findall(r"(?m)^config\s+(\w+)", (ROOT / "framework" / "Kconfig").read_text()))
        missing = [f"CRUX_FRAMEWORK_{kind}_{service}" for service in services
                   for kind in ("PREREQUISITE", "DEPENDENCY")
                   if f"CRUX_FRAMEWORK_{kind}_{service}" not in symbols]
        self.assertEqual([], missing)

    def test_the_glossary_defines_the_area_words(self):
        glossary = (ROOT / "docs" / "glossary.md").read_text()
        self.assertRegex(glossary, r"(?m)^\*\*Area words `framework` and `app`\.\*\*")


class ExternalNameLength(unittest.TestCase):
    def test_the_scan_finds_the_external_functions(self):
        names = external_functions()
        for name in ("crux_framework_start", "crux_app_channel_register", "crux_framework_boot_success_conditions",
                     "k_sys_fatal_error_handler"):
            self.assertIn(name, names)
        self.assertGreater(len(names), 150)

    def test_every_external_name_is_distinct_in_its_first_31_characters(self):
        self.assertEqual([], not_distinct(external_functions()))

    def test_every_external_name_has_an_area_word(self):
        # k_sys_fatal_error_handler() is Zephyr's name, which the framework implements.
        self.assertEqual([], sorted(n for n in external_functions()
                                    if not n.startswith(("crux_framework_", "crux_app_"))
                                    and n != "k_sys_fatal_error_handler"))

    def test_no_external_name_is_longer_than_40_characters(self):
        self.assertEqual([], sorted(n for n in external_functions() if len(n) > LONGEST))

    def test_the_scan_reads_declarations_and_skips_static_calls_and_types(self):
        text = ("/* int commented(void); */\n#define MACRO(x) (x)\n"
                "int crux_framework_one(void);\nconst char *\ncrux_framework_two(int a)\n{\n    return helper(a);\n}\n"
                "static int hidden(void) { return 0; }\nstatic void\nhidden_two(void)\n{\n}\n"
                "typedef int (*crux_framework_cb_t)(void);\nvoid crux_framework_three(int (*cb)(void), int b);\n")
        self.assertEqual(["crux_framework_one", "crux_framework_two", "crux_framework_three"], file_scope_functions(text))

    def test_two_names_with_the_same_first_31_characters_are_reported(self):
        names = ["crux_framework_contract_register_channel", "crux_framework_contract_register_status",
                 "crux_framework_start"]
        self.assertEqual([names[:2]], not_distinct(names))


# Section 2a of the naming standard: framework or app. The registered application-only types.
APP_TYPES = {"crux_app_t", "crux_app_context_t", "crux_app_channel_t", "crux_app_result_t",
             "crux_app_stop_reason_t", "crux_app_access_t"}
# The registered exception to N3: a restart also runs before init, when the caller has no context.
APP_WITHOUT_CONTEXT = {"crux_app_restart"}
PUBLIC = ROOT / "framework" / "include" / "crux"
PROTOTYPE = re.compile(r"\b(crux_\w+)\s*\(([^;{]*?)\)\s*;", re.S)
TYPEDEF_NAME = re.compile(r"\}\s*(crux_\w+)\s*;|typedef\s+struct\s+\w+\s+(crux_\w+)\s*;")
DEFINED = re.compile(r"\b(?:crux|CRUX)_\w+")


def header_code(path):
    """The header's text without comments and string literals."""
    return COMMENT.sub(" ", path.read_text())


def prototypes(text):
    """(name, first parameter) of each function declared in text."""
    return [(name, params.split(",")[0].strip()) for name, params in PROTOTYPE.findall(text)]


def declared_names(text):
    """Names a header introduces: functions, typedef names, enum constants and macros."""
    names = {name for name, _ in prototypes(text)}
    names |= {a or b for a, b in TYPEDEF_NAME.findall(text)}
    names |= set(re.findall(r"(?m)^\s*(CRUX_\w+)\s*(?:=|,)", text))
    names |= set(re.findall(r"(?m)^\s*#\s*define\s+(CRUX_\w+)", text))
    return names


def takes_context(first):
    return re.fullmatch(r"(?:const\s+)?crux_app_context_t\s*\*\s*\w*", first) is not None


class FrameworkOrApp(unittest.TestCase):
    def headers(self, prefix):
        return sorted(PUBLIC.glob(prefix + "*.h"))

    def test_a_public_function_is_app_exactly_when_it_takes_the_context_first(self):
        wrong = []
        for header in self.headers("app") + self.headers("framework"):
            for name, first in prototypes(header_code(header)):
                if name.startswith("crux_app_") != takes_context(first) and name not in APP_WITHOUT_CONTEXT:
                    wrong.append(f"{header.name}: {name}({first})")
        self.assertEqual([], wrong)

    def test_every_app_function_without_the_context_is_a_registered_exception(self):
        registry = (ROOT / "docs" / "naming-registry.md").read_text()
        exceptions = registry.split("## Registered exceptions", 1)[1].split("\n## ", 1)[0]
        functions = dict(pair for header in self.headers("app") for pair in prototypes(header_code(header)))
        for name in sorted(APP_WITHOUT_CONTEXT):
            self.assertIn(f"| `{name}()` | N3:", exceptions)
            self.assertFalse(takes_context(functions[name]), name)

    def test_app_headers_declare_only_app_names(self):
        for header in self.headers("app"):
            names = declared_names(header_code(header))
            self.assertTrue(names, header.name)
            self.assertEqual([], sorted(n for n in names if not n.startswith(("crux_app_", "CRUX_APP_"))),
                             header.name)

    def test_framework_headers_declare_only_framework_names(self):
        for header in self.headers("framework"):
            text = header_code(header)
            names = declared_names(text)
            self.assertTrue(names, header.name)
            self.assertEqual([], sorted(n for n in names if not n.startswith(("crux_framework_", "CRUX_FRAMEWORK_"))),
                             header.name)
            # The descriptor is named by its tag only.
            self.assertEqual(set(), set(re.findall(r"\bcrux_app_\w*", text)), header.name)

    def test_framework_h_names_the_descriptor_by_its_incomplete_tag(self):
        text = header_code(PUBLIC / "framework.h")
        self.assertRegex(text, r"(?m)^struct crux_app;")
        self.assertIn("crux_framework_start(const struct crux_app *app);", text)
        self.assertRegex(header_code(PUBLIC / "app.h"), r"typedef struct crux_app \{")

    def test_the_include_direction_is_app_to_framework(self):
        for header in self.headers("framework"):
            self.assertNotRegex(header.read_text(), r"#\s*include\s*<crux/app", header.name)
        self.assertRegex((PUBLIC / "app.h").read_text(), r"#include <crux/framework.h>")

    def test_every_app_type_is_registered(self):
        types = {n for header in self.headers("app") for n in declared_names(header_code(header))
                 if n.startswith("crux_app_") and n.endswith("_t")}
        self.assertEqual(set(), types - APP_TYPES)

    def test_no_build_name_uses_app_as_an_area(self):
        found = [f"{name}: {hit}" for name, text in tracked_text_files()
                 for hit in re.findall(r"\bCONFIG_CRUX_APP\w*|\bcrux::app\b|\bcrux\.app\.", text)]
        self.assertEqual([], found)

    def test_the_rule_finds_a_misplaced_function(self):
        text = ("int crux_app_framework_state(const crux_app_context_t *context);\n"
                "int crux_app_wrong(int x);\nint crux_framework_wrong(crux_app_context_t *c, int y);\n")
        self.assertEqual([True, False, False],
                         [name.startswith("crux_app_") == takes_context(first) for name, first in prototypes(text)])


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
        text = ("crux-controller ZEPHYR_CRUX_CONTROLLER_MODULE_DIR\n"
                "CRUX_CONTROLLER_WORKLOAD wonny-labs/crux-controller/blob/main/x.md samples/controller/a.c\n"
                "the controller framework, the controller state crux_framework_start CRUX_FRAMEWORK_OK <crux/app.h>\n")
        self.assertEqual([], old_names(text))


if __name__ == "__main__":
    unittest.main()
