# SPDX-License-Identifier: Apache-2.0
"""Build-level checks of the framework's health supervision (specification criterion 19): the task
watchdog runs without a hardware fallback, every task watchdog channel has a callback, and the base
image's build test refuses the options that a product build must not have."""

import hashlib
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]


def c_code(path):
    """A C file without its comments."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(), flags=re.S)


def sources():
    return sorted(p for tree in ("framework", "applications/managed_controller") for p in (ROOT / tree).rglob("*.c"))


class TaskWatchdogChannels(unittest.TestCase):
    def test_every_channel_has_a_callback_that_does_not_reset(self):
        calls = []
        for path in sources():
            code = c_code(path)
            for match in re.finditer(r"\btask_wdt_add\(\s*([^,]+),\s*([^,]+),", code):
                callback = match.group(2).strip()
                calls.append((path.name, callback))
                self.assertNotIn(callback, ("NULL", "0", "(void *)0"), path.name)
                self.assertRegex(callback, r"^[A-Za-z_]\w*$", path.name)
                body = code[code.index(f"static void {callback}("):]
                body = body[:body.index("\n}\n")]
                for word in ("sys_reboot", "crux_system_reset", "k_fatal_halt"):
                    self.assertNotIn(word, body, f"{path.name}: {callback}")
        # The one place that activates channels is the supervisor's port.
        self.assertEqual([("supervisor_zephyr.c", "channel_expired")], calls)

    def test_the_task_watchdog_has_no_hardware_behind_it(self):
        code = c_code(ROOT / "framework" / "ports" / "zephyr" / "supervisor_zephyr.c")
        self.assertIn("task_wdt_init(NULL)", code)
        self.assertIn("!IS_ENABLED(CONFIG_TASK_WDT_HW_FALLBACK)", code)
        kconfig = (ROOT / "framework" / "Kconfig").read_text()
        self.assertIn("depends on CRUX_SYSTEM && TASK_WDT && !TASK_WDT_HW_FALLBACK", kconfig)

    @ci_map.needs_tomllib
    def test_the_base_build_refuses_the_development_options_of_supervision(self):
        run = ci_map.run("base-config")
        for option in ("CONFIG_TASK_WDT_HW_FALLBACK=y", "CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG=y",
                       "CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION=y",
                       "CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG=y"):
            self.assertIn(option, run)
        self.assertIn("CONFIG_CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS", run)
        self.assertIn("timeout % 500", run)

    def test_fault_injection_cannot_reach_a_board_image(self):
        kconfig = (ROOT / "framework" / "Kconfig").read_text()
        block = kconfig[kconfig.index("config CRUX_FRAMEWORK_FAULT_INJECTION"):]
        block = block[:block.index("\nconfig ") if "\nconfig " in block else len(block)]
        self.assertIn("depends on BOARD_NATIVE_SIM", block)
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        self.assertIn("fault injection is for the native_sim scenarios only", cmake)


class ImageIdentity(unittest.TestCase):
    # Specification section 5.1: another image clears the boot counter. A product's update can change
    # only its application code, so the identity also names the application's commit (delivery stage 3).
    def test_the_identity_names_both_commits_and_the_configuration(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        self.assertIn('rev-parse HEAD', cmake)
        self.assertIn('-C "${APPLICATION_SOURCE_DIR}"', cmake)
        self.assertIn('CRUX_FRAMEWORK_IMAGE_ID_TEXT="${crux_framework_commit}-${crux_framework_application_commit}-'
                      '${crux_framework_config_hash}"', cmake)

    # The whole .config differs between workspace paths in its comment lines and in string values
    # that hold module paths (TF_PSA_CRYPTO_MODULE_DIR), so its hash made the image differ at another
    # path (rebuild comparison). The configuration hash is that of the normalised configuration with
    # the west workspace directory written as WEST_TOPDIR (scripts/framework/budgets/collect.py workspace_mapped_config).
    def configuration_hash_code(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        found = re.search(r'COMMAND "\$\{PYTHON_EXECUTABLE\}" -c\s+"([^"]*)"\s+'
                          r'"\$\{crux_framework_root\}/scripts/framework/budgets" "\$\{DOTCONFIG\}" '
                          r'"\$\{WEST_TOPDIR\}"', cmake)
        self.assertIsNotNone(found, "the configuration hash is not computed by scripts/framework/budgets/collect.py")
        self.assertNotIn("${", found.group(1))
        self.assertNotIn("\\", found.group(1))
        return found.group(1)

    def hash_of(self, code, content, topdir=""):
        with tempfile.TemporaryDirectory() as base:
            config = pathlib.Path(base) / ".config"
            config.write_bytes(content)
            return subprocess.run(
                [sys.executable, "-c", code, str(ROOT / "scripts" / "framework" / "budgets"), str(config), topdir],
                capture_output=True, text=True, check=True).stdout.strip()

    def test_the_configuration_hash_is_not_the_hash_of_the_whole_file(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        self.assertNotIn('file(SHA256 "${DOTCONFIG}"', cmake)
        self.assertIn("collect.workspace_mapped_config", self.configuration_hash_code())

    def test_the_configuration_hash_leaves_out_comments_and_keeps_disabled_options(self):
        code = self.configuration_hash_code()
        first = b"# hal_nxp (/first/modules/hal/nxp)\nCONFIG_A=y\n\n# CONFIG_B is not set\n"
        second = b"# hal_nxp (/second/another/depth/modules/hal/nxp)\nCONFIG_A=y\n# CONFIG_B is not set\n"
        expected = hashlib.sha256(b"CONFIG_A=y\n# CONFIG_B is not set\n").hexdigest()
        self.assertEqual(expected, self.hash_of(code, first))
        self.assertEqual(expected, self.hash_of(code, second))
        self.assertNotEqual(expected, self.hash_of(code, b"CONFIG_A=y\n"))
        self.assertNotEqual(expected, self.hash_of(code, b"CONFIG_A=n\n# CONFIG_B is not set\n"))

    def test_the_configuration_hash_writes_the_workspace_directory_as_west_topdir(self):
        code = self.configuration_hash_code()
        first = (b'CONFIG_DIR="/w/first/modules/crypto/tf-psa-crypto"\n'
                 b'CONFIG_TOP="/w/first"\nCONFIG_OTHER="/opt/sdk"\n')
        second = (b'CONFIG_DIR="/w/second/another/depth/modules/crypto/tf-psa-crypto"\n'
                  b'CONFIG_TOP="/w/second/another/depth"\nCONFIG_OTHER="/opt/sdk"\n')
        expected = hashlib.sha256(b'CONFIG_DIR="WEST_TOPDIR/modules/crypto/tf-psa-crypto"\n'
                                  b'CONFIG_TOP="WEST_TOPDIR"\nCONFIG_OTHER="/opt/sdk"\n').hexdigest()
        self.assertEqual(expected, self.hash_of(code, first, "/w/first"))
        self.assertEqual(expected, self.hash_of(code, second, "/w/second/another/depth/"))
        # Every value stays in the hash: another module path, a path outside the workspace or a
        # workspace that only shares a prefix changes it.
        self.assertNotEqual(expected, self.hash_of(
            code, first.replace(b"crypto/tf-psa-crypto", b"crypto/mbedtls"), "/w/first"))
        self.assertNotEqual(expected, self.hash_of(
            code, first.replace(b"/opt/sdk", b"/opt/other"), "/w/first"))
        self.assertNotEqual(expected, self.hash_of(
            code, first.replace(b"/w/first", b"/w/firstly"), "/w/first"))
        # Without a west workspace nothing is mapped.
        self.assertNotEqual(expected, self.hash_of(code, first))

    def test_a_failed_hash_stops_the_build_and_collect_py_is_a_configure_input(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        block = cmake[cmake.index('COMMAND "${PYTHON_EXECUTABLE}" -c'):]
        block = block[:block.index("CRUX_FRAMEWORK_IMAGE_ID_TEXT=")]
        self.assertIn("RESULT_VARIABLE crux_framework_config_result", block)
        self.assertIn("if(NOT crux_framework_config_result EQUAL 0)", block)
        self.assertIn("message(FATAL_ERROR", block)
        self.assertIn('CMAKE_CONFIGURE_DEPENDS "${crux_framework_root}/scripts/framework/budgets/collect.py"', block)

    # The diagnostic shows the difference of what crux-firmware-identity-v2 hashes: the normalised
    # configurations with each build's own west workspace written as WEST_TOPDIR.
    def test_the_rebuild_diagnostic_prints_the_difference_of_the_mapped_configurations(self):
        checks = (ROOT / "scripts" / "framework" / "ci" / "checks.toml").read_text()
        block = checks[checks.index('id = "rebuild-compare"'):]
        block = block[:block.index("[[check]]")]
        self.assertIn("collect.workspace_mapped_config", block)
        self.assertIn("collect.west_topdir", block)
        self.assertIn("difflib.unified_diff", block)


if __name__ == "__main__":
    unittest.main()
