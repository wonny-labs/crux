# SPDX-License-Identifier: Apache-2.0
"""The default size of Zephyr's network receive thread stack in an image with the Crux module.

With CONFIG_NET_TCP_ISN_RFC6528 that thread computes the initial sequence number of an incoming TCP
connection through PSA Crypto, for which Zephyr's default of 1500 bytes is too small. The number that
the default must cover is measured by tests/zephyr/net_rx_stack on an emulated Cortex-M. These checks
evaluate the real zephyr/Kconfig on the host.
"""
import os
from pathlib import Path
import re
import tempfile
import unittest

import test_board_neutral_zephyr as neutral

REPO = Path(__file__).resolve().parents[2]
# Zephyr sources a module's Kconfig before subsys/net, so a configdefault of the module comes first.
STUB = """
source "{module}"
config CRUX_MODULE
    bool "m"
config DNS_RESOLVER
    bool "dns"
config NET_TCP_ISN_RFC6528
    bool "isn"
config NET_RX_STACK_SIZE
    int "rx"
    default 1792 if DNS_RESOLVER
    default 1500
"""


class NetRxStackTextTest(unittest.TestCase):
    """Runs where Kconfiglib is missing too."""

    def test_the_module_sets_the_default_with_the_sequence_number_option(self):
        rule = r"configdefault NET_RX_STACK_SIZE\n\s+default 4096 if NET_TCP_ISN_RFC6528\n"
        self.assertTrue(re.search(rule, (REPO / "zephyr/Kconfig").read_text()), rule)


@unittest.skipUnless(neutral.KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class NetRxStackDefaultTest(unittest.TestCase):
    def rx_stack(self, **values):
        with tempfile.TemporaryDirectory() as tmp:
            # The one file of Zephyr that zephyr/Kconfig sources, with nothing that matters here.
            template = Path(tmp) / "subsys/logging/Kconfig.template.log_config"
            template.parent.mkdir(parents=True)
            template.touch()
            stub = Path(tmp) / "Kconfig"
            stub.write_text(STUB.replace("{module}", str(REPO / "zephyr/Kconfig")))
            previous = os.environ.copy()
            os.environ["srctree"] = tmp
            try:
                kconf = neutral.KCONFIGLIB.Kconfig(str(stub), warn=False)
            finally:
                os.environ.clear()
                os.environ.update(previous)
        for name, value in values.items():
            kconf.syms[name].set_value(value)
        return int(kconf.syms["NET_RX_STACK_SIZE"].str_value)

    def test_it_holds_the_sequence_number_computation(self):
        self.assertEqual(4096, self.rx_stack(NET_TCP_ISN_RFC6528="y"))
        self.assertEqual(4096, self.rx_stack(NET_TCP_ISN_RFC6528="y", DNS_RESOLVER="y"))

    def test_an_image_without_it_keeps_the_default_of_zephyr(self):
        self.assertEqual(1500, self.rx_stack())
        self.assertEqual(1792, self.rx_stack(DNS_RESOLVER="y"))

    def test_an_image_can_set_its_own_size(self):
        self.assertEqual(8192, self.rx_stack(NET_TCP_ISN_RFC6528="y", NET_RX_STACK_SIZE="8192"))


if __name__ == "__main__":
    unittest.main()
