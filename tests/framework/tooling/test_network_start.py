# SPDX-License-Identifier: Apache-2.0
"""Checks that the start-up does not wait for the Ethernet link.

The base image and the starter image's reference board set the static address with Zephyr's network
configuration library (NET_CONFIG_SETTINGS with NET_CONFIG_AUTO_INIT). Its SYS_INIT at the
APPLICATION level waits for the interface to come up for up to NET_CONFIG_INIT_TIMEOUT seconds, 30 by
default, before main() runs (Zephyr v4.5.0 subsys/net/lib/config/init.c, net_config_init_by_iface(),
and subsys/net/lib/config/Kconfig). With 0 it assigns the static address and returns at once. The
specification treats a link that is down as a degraded network, not as a reason to delay the start
(docs/framework/design/controller-framework-spec.md, section 4.7).

The native_sim scenario tests/framework/link_down runs the same configuration lines with the carrier
off; this file keeps its lines equal to those of the base image.
"""

import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
BASE = ROOT / "tests" / "framework" / "fixture" / "image" / "conf" / "base.conf"
TEMPLATE_BOARD = ROOT / "templates" / "product" / "app" / "boards" / "mimxrt1060_evk_mimxrt1062_qspi.conf"
PROBE = ROOT / "tests" / "framework" / "link_down" / "prj.conf"
FRAMEWORK_C = ROOT / "framework" / "src" / "framework.c"
PLATFORM_GAPS = ROOT / "docs" / "framework" / "design" / "controller-framework-platform-gaps.md"


def assignments(path):
    """{symbol: value} of a Kconfig fragment."""
    found = {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if line.startswith("CONFIG_"):
            symbol, value = line.split("=", 1)
            found[symbol] = value
    return found


def net_config(path):
    return {k: v for k, v in assignments(path).items() if k.startswith("CONFIG_NET_CONFIG_")}


class NoLinkWait(unittest.TestCase):
    def test_the_base_image_does_not_wait_for_the_link(self):
        self.assertEqual("y", assignments(BASE)["CONFIG_NET_CONFIG_AUTO_INIT"])
        self.assertEqual("0", assignments(BASE).get("CONFIG_NET_CONFIG_INIT_TIMEOUT"))

    def test_the_template_reference_board_does_not_wait_for_the_link(self):
        self.assertEqual("y", assignments(TEMPLATE_BOARD)["CONFIG_NET_CONFIG_AUTO_INIT"])
        self.assertEqual("0", assignments(TEMPLATE_BOARD).get("CONFIG_NET_CONFIG_INIT_TIMEOUT"))

    def test_the_link_down_scenario_uses_the_network_configuration_lines_of_the_base_image(self):
        self.assertTrue(PROBE.is_file(), PROBE)
        self.assertEqual(net_config(BASE), net_config(PROBE))
        self.assertEqual(net_config(BASE), net_config(TEMPLATE_BOARD))

    def test_no_comment_says_the_network_is_configured_before_main(self):
        # With the link down the interface comes up after main(); only the address is set before it.
        for path in (BASE, TEMPLATE_BOARD, FRAMEWORK_C, PLATFORM_GAPS):
            with self.subTest(path=path.relative_to(ROOT).as_posix()):
                text = " ".join(path.read_text().replace("#", " ").replace("*", " ").replace("`", "").split())
                self.assertNotIn("configured before main()", text)
                self.assertNotIn("up before main()", text.lower())


if __name__ == "__main__":
    unittest.main()
