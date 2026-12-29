# SPDX-License-Identifier: Apache-2.0
"""The receive limit of Crux Netif in the Zephyr module.

CONFIG_CRUX_NETIF_RECEIVE_LIMIT runs Zephyr's network receive thread below the threads that must go on during
a flood of received frames. zephyr/Kconfig sets Zephyr's options for it as defaults, and
components/netif/ports/zephyr/receive_limit_check.cmake refuses an image that sets other values, with which
the option would protect nothing.
"""

import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
PORT = ROOT / "components/netif/ports/zephyr"
CHECK = PORT / "receive_limit_check.cmake"
WORKERS = ("SECURITY_EVENT_DRAIN", "REBOOT_WORKER", "NETWORK_SETTINGS_WORKER", "WEB_SESSION_WORKER",
           "WEB_MANAGEMENT_WORKER", "CLI_CONSOLE")


def entry(kind, name):
    text = (ROOT / "zephyr/Kconfig").read_text()
    match = re.search(rf"^{kind} {name}\n(.*?)(?=^\S|\Z)", text, flags=re.DOTALL | re.MULTILINE)
    assert match, f"zephyr/Kconfig has no {kind} {name}"
    return match.group(1)


class Kconfig(unittest.TestCase):
    def test_the_limit_is_experimental_and_off_by_default(self):
        text = entry("config", "CRUX_NETIF_RECEIVE_LIMIT")
        self.assertNotRegex(text, r"(?m)^\s+default\b")
        self.assertRegex(text, r"(?m)^\s+bool\s+\"[^\"]*\[EXPERIMENTAL\]\"")

    def test_a_packet_filter_excludes_the_limit(self):
        # The filter drops a frame on the driver's thread, which gives the packet back at once.
        needed = re.findall(r"^\tdepends on (.*)$", entry("config", "CRUX_NETIF_RECEIVE_LIMIT"), flags=re.MULTILINE)
        self.assertIn("!NET_PKT_FILTER", " ".join(needed).split())

    def test_the_limit_places_the_receive_thread_and_nothing_else_does(self):
        self.assertEqual("\tdefault NET_TC_THREAD_PREEMPTIVE if CRUX_NETIF_RECEIVE_LIMIT\n",
                         entry("choice", "NET_TC_THREAD_TYPE"))
        self.assertIn("\tdefault y if CRUX_NETIF_RECEIVE_LIMIT\n", entry("configdefault", "NET_TC_THREAD_PRIO_CUSTOM"))
        self.assertIn("\tdefault 13 if CRUX_NETIF_RECEIVE_LIMIT\n",
                      entry("configdefault", "NET_TC_RX_THREAD_BASE_PRIO"))


class Refusals(unittest.TestCase):
    """receive_limit_check.cmake, run by CMake itself."""

    def run_check(self, **changed):
        if shutil.which("cmake") is None:
            self.skipTest("cmake is not installed")
        values = {"CONFIG_NET_TC_THREAD_PREEMPTIVE": "y", "CONFIG_NET_TC_THREAD_PRIO_CUSTOM": "y",
                  "CONFIG_NET_TC_RX_COUNT": "1", "CONFIG_NET_TC_RX_THREAD_BASE_PRIO": "13",
                  "CONFIG_NUM_PREEMPT_PRIORITIES": "15", "CONFIG_NET_TC_TX_COUNT": "0",
                  "CONFIG_NET_TC_TX_THREAD_BASE_PRIO": "0", "CONFIG_NET_TC_TX_THREAD_PRIO_SPREAD": "1",
                  "CONFIG_CRUX_CLI_CONSOLE_PRIORITY": "12", **changed}
        with tempfile.TemporaryDirectory() as folder:
            script = pathlib.Path(folder) / "check.cmake"
            script.write_text("".join(f'set({name} "{value}")\n' for name, value in values.items()) +
                              f'include("{CHECK.as_posix()}")\ncrux_netif_receive_limit_check()\n')
            done = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, check=False)
        return done.returncode, " ".join(done.stderr.split())

    def refused(self, expected, **changed):
        code, text = self.run_check(**changed)
        self.assertNotEqual(0, code, changed)
        self.assertIn(expected, text)

    def test_the_defaults_build(self):
        self.assertEqual((0, ""), self.run_check())

    def test_the_lowest_application_priority_builds(self):
        self.assertEqual((0, ""), self.run_check(CONFIG_NET_TC_RX_THREAD_BASE_PRIO="14"))

    def test_a_cooperative_receive_thread_is_refused(self):
        self.refused("CONFIG_NET_TC_THREAD_PREEMPTIVE=y", CONFIG_NET_TC_THREAD_PREEMPTIVE="")

    def test_a_receive_thread_without_its_own_priority_is_refused(self):
        self.refused("CONFIG_NET_TC_THREAD_PRIO_CUSTOM=y", CONFIG_NET_TC_THREAD_PRIO_CUSTOM="",
                     CONFIG_NET_TC_RX_THREAD_BASE_PRIO="")

    def test_a_priority_of_the_idle_thread_or_beyond_is_refused(self):
        for priority in ("15", "16"):
            with self.subTest(priority):
                self.refused("CONFIG_NUM_PREEMPT_PRIORITIES", CONFIG_NET_TC_RX_THREAD_BASE_PRIO=priority)

    def test_a_negative_priority_is_refused(self):
        # Zephyr uses the number as it is, so a negative one would make a cooperative thread.
        for priority in ("-1", "-16"):
            with self.subTest(priority):
                self.refused("CONFIG_NET_TC_RX_THREAD_BASE_PRIO must be 0 or more",
                             CONFIG_NET_TC_RX_THREAD_BASE_PRIO=priority, CONFIG_CRUX_CLI_CONSOLE_PRIORITY="-20")

    def test_transmit_threads_without_a_priority_for_each_are_refused(self):
        # The first transmit thread has the base priority, and each further one is a spread above it. With
        # a custom priority the base is 0 by default, so a second thread fails an assertion in net_tc.c.
        for count, base, spread in (("2", "0", "1"), ("3", "1", "1"), ("2", "3", "4")):
            with self.subTest(count=count, base=base, spread=spread):
                self.refused("CONFIG_NET_TC_TX_THREAD_BASE_PRIO", CONFIG_NET_TC_TX_COUNT=count,
                             CONFIG_NET_TC_TX_THREAD_BASE_PRIO=base, CONFIG_NET_TC_TX_THREAD_PRIO_SPREAD=spread)

    def test_transmit_threads_with_a_priority_for_each_build(self):
        for count, base, spread in (("0", "0", "1"), ("1", "0", "1"), ("2", "1", "1"), ("2", "4", "4")):
            with self.subTest(count=count, base=base, spread=spread):
                self.assertEqual((0, ""), self.run_check(
                    CONFIG_NET_TC_TX_COUNT=count, CONFIG_NET_TC_TX_THREAD_BASE_PRIO=base,
                    CONFIG_NET_TC_TX_THREAD_PRIO_SPREAD=spread))

    def test_other_receive_paths_are_refused(self):
        # No class: the driver's thread runs the network stack. Several: a full class drops the frame on
        # the driver's thread.
        for count in ("0", "2"):
            with self.subTest(count):
                self.refused("CONFIG_NET_TC_RX_COUNT=1", CONFIG_NET_TC_RX_COUNT=count)
        self.refused("CONFIG_NET_TC_RX_SKIP_FOR_HIGH_PRIO=n", CONFIG_NET_TC_RX_SKIP_FOR_HIGH_PRIO="y")

    def test_a_crux_service_worker_that_the_flood_would_stop_is_refused(self):
        for worker in WORKERS:
            symbol = f"CONFIG_CRUX_{worker}_PRIORITY"
            for priority in ("13", "14"):
                with self.subTest(symbol, priority=priority):
                    self.refused(symbol, **{symbol: priority})

    def test_the_workers_are_those_that_the_module_places(self):
        source = (ROOT / "components/service_priority/ports/zephyr/service_priority_zephyr.c").read_text()
        self.assertEqual(sorted(WORKERS),
                         sorted(re.findall(r"^CRUX_SERVICE_PRIORITY_CHECK\(CONFIG_CRUX_(\w+)_PRIORITY\)", source,
                                           flags=re.MULTILINE)))

    def test_the_module_runs_the_check(self):
        text = (PORT / "CMakeLists.txt").read_text()
        guarded = text[text.index("if(CONFIG_CRUX_NETIF_RECEIVE_LIMIT)"):]
        guarded = guarded[:guarded.index("endif()")]
        self.assertIn("receive_limit_check.cmake", guarded)
        self.assertIn("crux_netif_receive_limit_check()", guarded)


if __name__ == "__main__":
    unittest.main()
