# SPDX-License-Identifier: Apache-2.0
"""Checks of the roles of a product, CRUX_FRAMEWORK_PRODUCT_ROLES of framework/Kconfig.

The host test test_product_roles.c runs the rules of a table. This file compares the list of published
permissions with the public headers and holds what framework.c and the Access start do with a table,
which no host test compiles; the scenarios of tests/framework/roles run it.
"""

import re
import unittest

from test_framework_ssh import ROOT, c_code, cmake_code, function_body, guarded, read

OPTION = "CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES"
STRING_PERMISSION = re.compile(r'(?m)^\s*#\s*define\s+(\w*PERMISSION\w*)\s+"([^"]*)"')
# Every role holds the first one without naming it. Nobody may hold the second one
# (docs/network-settings-service.md).
LEFT_OUT = {"access.self", "network.private"}


def public_permissions():
    """The permissions that a public header of a component or of the framework defines."""
    found = {}
    for tree in ("components", "framework/include"):
        for path in sorted((ROOT / tree).rglob("*.h")):
            if "include" in path.relative_to(ROOT).parts:
                for name, text in STRING_PERMISSION.findall(path.read_text()):
                    found[text] = f"{path.relative_to(ROOT).as_posix()}: {name}"
    return found


def administrator_permissions():
    """The permissions of the administrator, in the order of management_policy.c."""
    names = dict(re.findall(r'#define (MANAGEMENT_PERMISSION_\w+) "([^"]+)"',
                            read("framework/src/management_policy.h")))
    code = c_code(read("framework/src/management_policy.c"))
    block = re.search(r"administrator_permissions\[[^\]]*\]\s*=\s*\{(.*?)\};", code, re.DOTALL)
    return [names[symbol] for symbol in re.findall(r"MANAGEMENT_PERMISSION_\w+", block.group(1))]


class PublishedPermissions(unittest.TestCase):
    def test_the_administrator_holds_every_permission_of_the_public_headers(self):
        public = public_permissions()
        self.assertTrue(LEFT_OUT <= set(public), public)
        self.assertEqual({}, {text: where for text, where in public.items()
                              if text not in LEFT_OUT and text not in administrator_permissions()})

    def test_the_administrator_holds_nothing_that_no_public_header_defines(self):
        held = administrator_permissions()
        self.assertEqual(len(held), len(set(held)))
        self.assertEqual(set(), set(held) - set(public_permissions()))
        self.assertNotIn("log.private", held)

    def test_the_scan_finds_the_names_without_the_usual_pattern(self):
        self.assertEqual([("CRUX_REBOOT_PERMISSION", "system.reboot")],
                         STRING_PERMISSION.findall('#define CRUX_REBOOT_PERMISSION "system.reboot"\n'
                                                   "#define CRUX_ACCESS_PERMISSION_MAX 63u\n"))

    def test_the_document_lists_exactly_the_published_permissions(self):
        text = read("docs/framework/capabilities.md")
        section = text.split("### Published permissions", 1)[1].split("\n#", 1)[0]
        self.assertEqual(sorted(administrator_permissions()),
                         sorted(re.findall(r"(?m)^\| `([a-z.]+)` \|", section)))


class Option(unittest.TestCase):
    def test_it_is_off_unless_the_product_turns_it_on(self):
        kconfig = read("framework/Kconfig")
        entry = kconfig.split("config CRUX_FRAMEWORK_PRODUCT_ROLES\n", 1)[1].split("\nconfig ", 1)[0]
        self.assertNotRegex(entry, r"\n\tdefault ")
        self.assertIn("\n\tdepends on CRUX_FRAMEWORK_ACCESS\n", entry)

    def test_only_an_image_with_the_option_needs_the_table(self):
        build = cmake_code(read("framework/CMakeLists.txt"))
        block = re.search(rf"if\({OPTION}\)(.*?)endif\(\)", build, re.DOTALL)
        self.assertIsNotNone(block)
        self.assertIn("framework/src/product_roles.c", block.group(1))
        code = c_code(read("framework/src/framework.c"))
        uses = [match.start() for match in re.finditer(r"&crux_app_access\b", code)]
        self.assertEqual(1, len(uses))
        self.assertTrue(guarded(code, uses[0], OPTION))


class Start(unittest.TestCase):
    def setUp(self):
        self.code = c_code(read("framework/src/framework.c"))
        self.access = c_code(read("framework/compose/access_start.c"))

    def test_the_roles_are_chosen_before_access_starts(self):
        phase = function_body(self.code, "static int phase_storage_and_access(void)")
        self.assertLess(phase.index("choose_roles()"), phase.index("crux_framework_mgmt_port_core_start("))

    def test_a_refused_table_degrades_access_and_holds_the_confirmation_of_an_update(self):
        phase = function_body(self.code, "static int phase_storage_and_access(void)")
        self.assertRegex(" ".join(phase.split()),
                         r"set_health\(SERVICE_ACCESS, health\);.*if \(core_started && roles_refused\(\)\) \{ "
                         r"set_health\(SERVICE_ACCESS, SERVICE_DEGRADED\); "
                         r"atomic_store\(&fw\.management_step_failed, true\); \}")

    def test_access_starts_with_the_administrator_when_it_refuses_the_roles(self):
        # The check of the policy is the first step of crux_access_init() and changes nothing, so a
        # second call is allowed (<crux/access.h>).
        core = " ".join(function_body(
            self.access, "management_port_status_t crux_framework_mgmt_port_core_start(").split())
        self.assertRegex(core, r"copy_policy\(config->policy\); crux_access_result_t \w+ = "
                               r"crux_access_init\(&access_policy\); "
                               r"if \(\w+ == CRUX_ACCESS_ERR_INVALID_ARGUMENT && config->policy->role_count > 1u\) \{")
        self.assertIn("copy_policy(crux_framework_mgmt_policy_get());", core)
        self.assertEqual(2, core.count("crux_access_init(&access_policy)"))


if __name__ == "__main__":
    unittest.main()
