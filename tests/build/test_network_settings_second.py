# SPDX-License-Identifier: Apache-2.0
"""The second network interface of the network settings service in the Zephyr module.

CONFIG_CRUX_NETWORK_SETTINGS_SECOND adds one source, one definition and one place in the configuration table.
The behaviour is host tested (tests/network_settings/second.c) and Crux's port runs on native_sim
(tests/framework/network_second). This file holds the option, the public headers and the refusal.
"""

import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
COMPONENT = ROOT / "components/network_settings"
PORT = COMPONENT / "ports/zephyr"
HEADERS = [COMPONENT / "include/crux" / name for name in
           ("network_settings_second.h", "network_settings_second_port.h", "network_settings_second_filter.h")]
# A product's own port, with the public header only.
PRODUCT = """
#include <crux/network_settings_second_port.h>

bool crux_network_second_port_apply(const crux_network_settings_t *settings)
{
    return settings != NULL;
}

bool crux_network_second_port_running(crux_network_settings_t *settings)
{
    return settings == NULL;
}

bool crux_network_second_port_dhcp_start(void)
{
    return false;
}

void crux_network_second_port_dhcp_stop(void)
{
}

void crux_network_second_port_dhcp_lease(crux_network_lease_t *lease)
{
    lease->state = CRUX_NETWORK_LEASE_SEARCHING;
}
"""


def entry(kind, name):
    text = (ROOT / "zephyr/Kconfig").read_text()
    match = re.search(rf"^{kind} {name}\n(.*?)(?=^\S|\Z)", text, flags=re.DOTALL | re.MULTILINE)
    assert match, f"zephyr/Kconfig has no {kind} {name}"
    return match.group(1)


class PublicHeaders(unittest.TestCase):
    def compile(self, source):
        roots = [f"-I{ROOT / 'components' / name / 'include'}"
                 for name in ("network_settings", "access", "config_service", "configuration")]
        return subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
                               "-Wmissing-prototypes", *roots, "-fsyntax-only", "-x", "c", "-"],
                              input=source, capture_output=True, text=True, check=False)

    def test_a_product_can_define_the_five_functions_with_this_header_only(self):
        done = self.compile(PRODUCT)
        self.assertEqual(0, done.returncode, done.stderr)
        # -Wmissing-prototypes refuses a definition that no header declared.
        self.assertNotEqual(0, self.compile(PRODUCT.replace("settings_second_port.h", "settings.h")).returncode)

    def test_the_headers_name_no_native_type(self):
        for header in HEADERS:
            self.assertNotRegex(header.read_text(), r"net_if\b|#\s*include\s*<zephyr/", header.name)


class Module(unittest.TestCase):
    def test_it_is_off_by_default_and_the_device_never_forwards(self):
        text = entry("config", "CRUX_NETWORK_SETTINGS_SECOND")
        self.assertNotRegex(text, r"(?m)^\s+default\s+y\b")
        self.assertRegex(text, r"(?m)^\s+bool\s+\"[^\"]*\[EXPERIMENTAL\]\"")
        needed = " ".join(re.findall(r"^\tdepends on (.*)$", text, flags=re.MULTILINE)).split()
        for symbol in ("CRUX_NETWORK_SETTINGS", "!CRUX_NETWORK_SETTINGS_NO_APPLY", "!NET_IPV4_FORWARDING",
                       "!NET_IPV6_FORWARDING"):
            self.assertIn(symbol, needed)

    def test_two_interfaces_get_an_ipv4_configuration_by_default(self):
        self.assertIn("\tdefault 2 if CRUX_NETWORK_SETTINGS_SECOND\n", entry("configdefault", "NET_IF_MAX_IPV4_COUNT"))

    def test_the_filter_is_an_option_of_its_own_that_brings_what_it_needs(self):
        text = entry("config", "CRUX_NETWORK_SETTINGS_SECOND_FILTER")
        self.assertNotRegex(text, r"(?m)^\s+default\s+y\b")
        self.assertIn("\tdepends on CRUX_NETWORK_SETTINGS_SECOND\n", text)
        for symbol in ("NET_PKT_FILTER", "NET_PKT_FILTER_LOCAL_IN_HOOK"):
            self.assertIn(f"\tselect {symbol}\n", text)
        build = (PORT / "CMakeLists.txt").read_text()
        guarded = build.partition("if(CONFIG_CRUX_NETWORK_SETTINGS_SECOND_FILTER)")[2].partition("\nendif()")[0]
        self.assertIn("network_second_filter_zephyr.c", guarded)
        self.assertEqual(1, build.count("network_second_filter_zephyr.c"))

    def test_the_source_and_the_definition_are_built_only_under_the_option(self):
        text = (PORT / "CMakeLists.txt").read_text()
        head, _, tail = text.partition("if(CONFIG_CRUX_NETWORK_SETTINGS_SECOND)")
        guarded, _, after = tail.partition("\nendif()")
        for part in ("network_settings_second.c", "CRUX_NETWORK_SETTINGS_SECOND=1", "second_check.cmake"):
            self.assertIn(part, guarded)
            self.assertNotIn(part, head)
            self.assertNotIn(part, after)
        self.assertIn("crux_network_settings_second_check()", guarded)


class Refusal(unittest.TestCase):
    """second_check.cmake, run by CMake itself."""

    def run_check(self, count, route="y", up=""):
        if shutil.which("cmake") is None:
            self.skipTest("cmake is not installed")
        with tempfile.TemporaryDirectory() as folder:
            script = pathlib.Path(folder) / "check.cmake"
            script.write_text(f'set(CONFIG_NET_IF_MAX_IPV4_COUNT "{count}")\n'
                              f'set(CONFIG_NET_IPV4_ROUTE "{route}")\n'
                              f'set(CONFIG_NET_DEFAULT_IF_UP "{up}")\n'
                              f'include("{(PORT / "second_check.cmake").as_posix()}")\n'
                              "crux_network_settings_second_check()\n")
            done = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, check=False)
        return done.returncode, " ".join(done.stderr.split())

    def test_one_place_for_an_ipv4_configuration_is_refused(self):
        code, text = self.run_check(1)
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_NET_IF_MAX_IPV4_COUNT", text)
        self.assertEqual((0, ""), self.run_check(2))

    def test_an_image_that_ignores_the_default_router_is_refused(self):
        code, text = self.run_check(2, route="")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_NET_IPV4_ROUTE", text)

    def test_a_default_interface_that_follows_the_link_is_refused(self):
        code, text = self.run_check(2, up="y")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_NET_DEFAULT_IF_UP", text)


if __name__ == "__main__":
    unittest.main()
