# SPDX-License-Identifier: Apache-2.0
"""The DHCP option of the network settings service in the Zephyr module.

CONFIG_CRUX_NETWORK_SETTINGS_DHCP offers DHCP beside a static address. A lease may set the address, the
netmask and the gateway only: a server on the network must not choose the time server, the name server or
the log server of a device (RFC 2131, section 7). Kconfig turns Zephyr's options for those off by default,
and components/network_settings/ports/zephyr/dhcp_check.cmake refuses an image that turns one on again.
"""

import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
PORT = ROOT / "components/network_settings/ports/zephyr"
CHECK = PORT / "dhcp_check.cmake"
HEADER = ROOT / "components/network_settings/include/crux/network_settings_dhcp_port.h"
# A product's own port, with the public header only.
PRODUCT = """
#include <crux/network_settings_dhcp_port.h>

bool crux_network_settings_port_dhcp_start(void)
{
    return false;
}

void crux_network_settings_port_dhcp_stop(void)
{
}

void crux_network_settings_port_dhcp_lease(crux_network_lease_t *lease)
{
    lease->state = CRUX_NETWORK_LEASE_SEARCHING;
}
"""


def entry(kind, name):
    text = (ROOT / "zephyr/Kconfig").read_text()
    match = re.search(rf"^{kind} {name}\n(.*?)(?=^\S|\Z)", text, flags=re.DOTALL | re.MULTILINE)
    assert match, f"zephyr/Kconfig has no {kind} {name}"
    return match.group(1)


class PublicHeader(unittest.TestCase):
    def compile(self, source):
        roots = [f"-I{ROOT / 'components' / name / 'include'}"
                 for name in ("network_settings", "access", "config_service", "configuration")]
        return subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
                               "-Wmissing-prototypes", *roots, "-fsyntax-only", "-x", "c", "-"],
                              input=source, capture_output=True, text=True, check=False)

    def test_a_product_can_define_the_three_functions_with_this_header_only(self):
        done = self.compile(PRODUCT)
        self.assertEqual(0, done.returncode, done.stderr)
        # -Wmissing-prototypes refuses a definition that no header declared.
        self.assertNotEqual(0, self.compile(PRODUCT.replace("settings_dhcp_port.h", "settings.h")).returncode)

    def test_the_header_names_no_native_type(self):
        self.assertNotRegex(HEADER.read_text(), r"net_if\b|#\s*include\s*<zephyr/")


class Kconfig(unittest.TestCase):
    def test_dhcp_is_off_by_default_and_needs_the_client_and_a_port_that_applies(self):
        text = entry("config", "CRUX_NETWORK_SETTINGS_DHCP")
        self.assertNotRegex(text, r"(?m)^\s+default\s+y\b")
        self.assertRegex(text, r"(?m)^\s+bool\s+\"[^\"]*\[EXPERIMENTAL\]\"")
        needed = " ".join(re.findall(r"^\tdepends on (.*)$", text, flags=re.MULTILINE)).split()
        for symbol in ("CRUX_NETWORK_SETTINGS", "NET_DHCPV4", "!CRUX_NETWORK_SETTINGS_NO_APPLY"):
            self.assertIn(symbol, needed)

    def test_a_lease_sets_no_time_and_no_name_server_by_default(self):
        for symbol in ("NET_DHCPV4_OPTION_NTP_SERVER", "NET_DHCPV4_OPTION_DNS_ADDRESS"):
            self.assertIn("\tdefault n if CRUX_NETWORK_SETTINGS_DHCP\n", entry("configdefault", symbol))

    def test_the_interface_has_a_place_for_a_new_address_beside_a_held_one(self):
        self.assertRegex(entry("configdefault", "NET_IF_UNICAST_IPV4_ADDR_COUNT"),
                         r"\tdefault 2 if CRUX_NETWORK_SETTINGS_DHCP\b")


class Refusals(unittest.TestCase):
    """dhcp_check.cmake, run by CMake itself."""

    def run_check(self, **changed):
        if shutil.which("cmake") is None:
            self.skipTest("cmake is not installed")
        values = {"CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT": "2", **changed}
        with tempfile.TemporaryDirectory() as folder:
            script = pathlib.Path(folder) / "check.cmake"
            script.write_text("".join(f'set({name} "{value}")\n' for name, value in values.items()) +
                              f'include("{CHECK.as_posix()}")\ncrux_network_settings_dhcp_check()\n')
            done = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, check=False)
        return done.returncode, " ".join(done.stderr.split())

    def test_an_image_that_takes_only_an_address_builds(self):
        self.assertEqual((0, ""), self.run_check())

    def test_a_lease_that_would_choose_a_server_is_refused(self):
        for symbol in ("CONFIG_NET_DHCPV4_OPTION_NTP_SERVER", "CONFIG_NET_DHCPV4_OPTION_DNS_ADDRESS",
                       "CONFIG_LOG_BACKEND_NET_USE_DHCPV4_OPTION"):
            with self.subTest(symbol):
                code, text = self.run_check(**{symbol: "y"})
                self.assertNotEqual(0, code)
                self.assertIn(f"{symbol}=n", text)

    def test_one_place_for_addresses_is_refused(self):
        code, text = self.run_check(CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT="1")
        self.assertNotEqual(0, code)
        self.assertIn("CONFIG_NET_IF_UNICAST_IPV4_ADDR_COUNT", text)

    def test_the_module_runs_the_check_and_defines_the_choice(self):
        text = (PORT / "CMakeLists.txt").read_text()
        guarded = text[text.index("if(CONFIG_CRUX_NETWORK_SETTINGS_DHCP)"):]
        guarded = guarded[:guarded.index("endif()")]
        self.assertIn("dhcp_check.cmake", guarded)
        self.assertIn("crux_network_settings_dhcp_check()", guarded)
        self.assertRegex(guarded, r"target_compile_definitions\(crux_network_settings_zephyr PRIVATE\s+"
                                  r"CRUX_NETWORK_SETTINGS_DHCP=1\)")


if __name__ == "__main__":
    unittest.main()
