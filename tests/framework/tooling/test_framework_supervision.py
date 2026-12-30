# SPDX-License-Identifier: Apache-2.0
"""Build-level checks of the framework's health supervision (specification criterion 19): the task
watchdog runs without a hardware fallback, every task watchdog channel has a callback, and the base
image's build test refuses the options that a product build must not have."""

import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests" / "build"))
from test_board_neutral_zephyr import KCONFIGLIB  # noqa: E402

# The tooling check of CI sets this, so that the CMake tests of the image identity cannot skip there.
REQUIRE_CMAKE = os.environ.get("CRUX_FRAMEWORK_REQUIRE_CMAKE") == "1"


def c_code(path):
    """A C file without its comments."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", path.read_text(), flags=re.S)


def sources():
    return sorted(p for tree in ("framework", "tests/framework/fixture/image") for p in (ROOT / tree).rglob("*.c"))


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


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class StatusItemLimit(unittest.TestCase):
    """The range of CRUX_FRAMEWORK_APP_STATUS_ITEMS in framework/Kconfig, evaluated, against the table
    of framework/compose/supervision_start.c: a value that Kconfig accepts must also compile."""

    SSH = "CRUX_FRAMEWORK_SSH"
    MANAGEMENT = "CRUX_FRAMEWORK_MANAGEMENT"

    def largest_application_count(self, options):
        kconfig = (ROOT / "framework" / "Kconfig").read_text()
        block = re.search(r"^config CRUX_FRAMEWORK_APP_STATUS_ITEMS\n(?:[\t ].*\n|\n)+", kconfig, re.M).group()
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "Kconfig"
            path.write_text("".join(f'config {name}\n\tbool "{name}"\n' for name in (self.SSH, self.MANAGEMENT))
                            + block)
            kconf = KCONFIGLIB.Kconfig(str(path), warn=False)
        for name in options:
            kconf.syms[name].set_value("y")
        items = kconf.syms["CRUX_FRAMEWORK_APP_STATUS_ITEMS"]
        largest = -1
        for value in range(100):
            items.set_value(str(value))
            if items.str_value == str(value):
                largest = value
        return largest

    def framework_count(self, options):
        code = c_code(ROOT / "framework" / "compose" / "supervision_start.c")
        table = re.search(r"framework_items\[\] = \{(.*?)\n\};", code, re.S).group(1)
        table = re.sub(r"#ifdef CONFIG_(\w+)\n(.*?)#endif",
                       lambda match: match.group(2) if match.group(1) in options else "", table, flags=re.S)
        self.assertNotIn("#", table)
        return len(re.findall(r'"device\.', table))

    def test_the_largest_accepted_value_fits_the_status_service(self):
        header = (ROOT / "components/mgmt_status/include/crux/management_status.h").read_text()
        limit = int(re.search(r"#define CRUX_MGMT_STATUS_PROJECT_ITEMS_MAX (\d+)u", header).group(1))
        for options in ((), (self.MANAGEMENT,), (self.SSH,), (self.SSH, self.MANAGEMENT)):
            with self.subTest(options=options):
                self.assertLessEqual(self.framework_count(options) + self.largest_application_count(options), limit)


def function_body(code, signature):
    body = code[code.index(signature):]
    return body[:body.index("\n}\n")]


class AlarmResetWiring(unittest.TestCase):
    """The parts of the reset after an alarm that no host test runs: what framework.c and the reboot
    thread give to alarm_reset.c, whose rules tests/framework/host/test_alarm_reset.c checks."""

    def setUp(self):
        self.code = c_code(ROOT / "framework" / "src" / "framework.c")
        self.thread = c_code(ROOT / "framework" / "ports" / "zephyr" / "reboot_zephyr.c")

    def test_every_check_of_the_device_is_asked(self):
        hold = function_body(self.thread, "static const char *alarm_hold(void)")
        for check in (".app_stopped = crux_framework_control_stopped_app,", ".faulted = faulted,",
                      ".saving = save_pending,"):
            self.assertIn(check, hold)
        self.assertRegex(hold, r"#ifdef CONFIG_CRUX_FRAMEWORK_UPDATE\n"
                               r"\s*\.update = crux_framework_update_holds_reset,\n#endif")
        self.assertIn("return crux_framework_alarm_reset_hold(crux_framework_supv_port_uptime_ms(), &alarm_checks);",
                      hold)
        self.assertIn("return crux_framework_supv_port_fault(&reason, name);",
                      function_body(self.thread, "static bool faulted(void)"))
        self.assertRegex(function_body(self.thread, "static bool save_pending(void)"),
                         r"#ifdef CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS\n"
                         r"\s*return crux_framework_network_save_pending\(NULL\);")
        self.assertIn(".hold = alarm_hold,", function_body(self.thread, "static const char *alarm_reset(void)"))

    def test_a_stop_that_waits_or_runs_counts_as_stopped(self):
        body = function_body(self.code, "bool crux_framework_control_stopped_app(void)")
        self.assertRegex(body, r"return crux_framework_requests_stop_waits\(&fw\.requests\) \|\|\s*"
                               r"crux_framework_contract_stopped\(&fw\.app\);")

    def test_the_boot_gives_what_it_knows_about_the_reset_before_it(self):
        boot = function_body(self.code, "static void decide_boot(void)")
        for field in (".boot_class = decision->boot_class,", ".region_valid = fw.boot.region_valid,",
                      ".cause_captured = fw.cause_status == CRUX_OK,", ".causes = fw.cause.causes,",
                      ".supported = fw.cause.supported,"):
            self.assertIn(field, boot)
        self.assertRegex(boot, r"crux_framework_alarm_reset_init\(\(uint32_t\)CONFIG_CRUX_FRAMEWORK_ALARM_RESET_DELAY_S "
                               r"\* 1000u,\s*crux_framework_alarm_reset_after_own\(&before\)\);")

    def test_the_pass_has_a_feed_of_its_own_and_comes_before_the_gate_opens(self):
        # A planned stop can take most of the reload period. The gate that refuses operator requests
        # opens again only when no reset of any kind has followed.
        run = function_body(self.thread, "static void reboot_run(")
        self.assertRegex(run, r"#ifdef CONFIG_CRUX_FRAMEWORK_ALARM_RESET\n"
                              r"\s*crux_framework_supv_port_feed_channel\(channel\);\n"
                              r"\s*crux_framework_alarm_reset_pass\(&alarm_reset_port\);\n#endif\n"
                              r"\s*crux_framework_control_reset_abandoned\(\);")


@unittest.skipUnless(KCONFIGLIB, "Kconfiglib is not available (pip kconfiglib, or ZEPHYR_BASE)")
class AlarmResetOptions(unittest.TestCase):
    """The reset after an alarm that lasts (specification section 4.3): only a product that asks for it
    has it, and a time that is too short for a slow but working service is refused."""

    OPTION = "CRUX_FRAMEWORK_ALARM_RESET"
    DELAY = "CRUX_FRAMEWORK_ALARM_RESET_DELAY_S"
    NEEDS = ("CRUX_FRAMEWORK_REBOOT", "CRUX_FRAMEWORK_TIME_SYNC", "CRUX_FRAMEWORK_SSH")

    def symbols(self, options):
        kconfig = (ROOT / "framework" / "Kconfig").read_text()
        blocks = [re.search(rf"^config {name}\n(?:[\t ].*\n|\n)+", kconfig, re.M).group()
                  for name in (self.OPTION, self.DELAY)]
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "Kconfig"
            path.write_text("".join(f'config {name}\n\tbool "{name}"\n' for name in self.NEEDS) + "".join(blocks))
            kconf = KCONFIGLIB.Kconfig(str(path), warn=False)
        for name in options:
            kconf.syms[name].set_value("y")
        return kconf.syms

    def test_it_is_off_by_default(self):
        self.assertEqual("n", self.symbols(self.NEEDS)[self.OPTION].str_value)

    def test_it_needs_the_reboot_thread_and_a_service_with_an_alarm(self):
        reboot, time, ssh = self.NEEDS
        for options, expected in (((reboot, time), "y"), ((reboot, ssh), "y"), ((reboot,), "n"),
                                  ((time, ssh), "n")):
            with self.subTest(options=options):
                self.assertEqual(expected, self.symbols((*options, self.OPTION))[self.OPTION].str_value)

    def test_the_time_is_at_least_ten_times_the_alarm_limit_of_ssh_and_at_most_a_day(self):
        code = c_code(ROOT / "framework" / "src" / "framework.c")
        limit_s = int(re.search(r"#define ALARM_SSH_MS (\d+)u", code).group(1)) // 1000
        delay = self.symbols((*self.NEEDS, self.OPTION))[self.DELAY]
        self.assertEqual("3600", delay.str_value)
        for value, accepted in ((0, False), (10 * limit_s - 1, False), (10 * limit_s, True), (86400, True),
                                (86401, False)):
            with self.subTest(value=value):
                delay.set_value(str(value))
                self.assertEqual(accepted, delay.str_value == str(value))


class FatalErrorReset(unittest.TestCase):
    def test_the_reset_cause_is_kept_for_the_fault_path_before_its_flags_are_cleared(self):
        code = c_code(ROOT / "framework" / "src" / "framework.c")
        calls = re.findall(r"\b(crux_system_reset_cause_get|crux_framework_recovery_cause|"
                           r"crux_system_reset_cause_clear|crux_framework_recovery_boot)\(", code)
        self.assertEqual(["crux_system_reset_cause_get", "crux_framework_recovery_cause",
                          "crux_system_reset_cause_clear", "crux_framework_recovery_boot"], calls)

    def test_only_the_fatal_error_handler_resets_without_crux_system(self):
        # The boundary check allows the header for the whole adapter zone; this keeps its one use.
        users = [p.relative_to(ROOT).as_posix() for p in sources()
                 if re.search(r"zephyr/sys/reboot\.h|\bsys_reboot\(", c_code(p))]
        self.assertEqual(["framework/ports/zephyr/fatal_zephyr.c"], users)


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
    # path (rebuild comparison). The configuration hash is the configuration_sha256 of
    # crux-firmware-identity-v2: the normalised configuration with the west workspace directory written as
    # WEST_TOPDIR. The build helper framework/cmake/image_identity.cmake (ADR-0032 M2) runs
    # scripts/firmware_identity.py for it; the budget collector is not part of the image build.
    HELPER = ROOT / "framework" / "cmake" / "image_identity.cmake"

    def test_the_image_build_uses_the_helper_and_no_ci_tool(self):
        cmake = (ROOT / "framework" / "CMakeLists.txt").read_text()
        self.assertNotIn('file(SHA256 "${DOTCONFIG}"', cmake)
        self.assertNotIn("scripts/framework/budgets", cmake)
        self.assertNotIn("collect", cmake)
        self.assertIn('include("${crux_framework_root}/framework/cmake/image_identity.cmake")', cmake)
        self.assertIn('crux_framework_configuration_hash(crux_framework_config_hash "${crux_framework_root}" '
                      '"${DOTCONFIG}" "${WEST_TOPDIR}")', cmake)
        helper = self.HELPER.read_text()
        self.assertIn("scripts/firmware_identity.py", helper)
        self.assertIn("configuration-sha256", helper)

    def run_helper(self, content=None, topdir=""):
        """Run the helper's function in CMake script mode on a .config, as the image build calls it."""
        if not shutil.which("cmake"):
            if REQUIRE_CMAKE:
                raise AssertionError("cmake is not installed, and CRUX_FRAMEWORK_REQUIRE_CMAKE=1 requires it")
            self.skipTest("cmake is not installed")
        with tempfile.TemporaryDirectory() as base:
            config = pathlib.Path(base) / ".config"
            if content is not None:
                config.write_bytes(content)
            script = pathlib.Path(base) / "run.cmake"
            script.write_text(
                f'include("{self.HELPER.as_posix()}")\n'
                f'crux_framework_configuration_hash(out "{ROOT.as_posix()}" "{config.as_posix()}" "{topdir}")\n'
                'message(STATUS "hash=${out}")\n'
                'get_property(deps DIRECTORY PROPERTY CMAKE_CONFIGURE_DEPENDS)\n'
                'message(STATUS "deps=${deps}")\n')
            return subprocess.run(["cmake", f"-DPYTHON_EXECUTABLE={sys.executable}", "-P", str(script)],
                                  capture_output=True, text=True)

    def hash_of(self, content, topdir=""):
        result = self.run_helper(content, topdir)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        found = re.search(r"hash=([0-9a-f]{64})\b", result.stdout + result.stderr)
        self.assertIsNotNone(found, result.stdout + result.stderr)
        return found.group(1)

    def test_the_configuration_hash_leaves_out_comments_and_keeps_disabled_options(self):
        first = b"# hal_nxp (/first/modules/hal/nxp)\nCONFIG_A=y\n\n# CONFIG_B is not set\n"
        second = b"# hal_nxp (/second/another/depth/modules/hal/nxp)\nCONFIG_A=y\n# CONFIG_B is not set\n"
        expected = hashlib.sha256(b"CONFIG_A=y\n# CONFIG_B is not set\n").hexdigest()
        self.assertEqual(expected, self.hash_of(first))
        self.assertEqual(expected, self.hash_of(second))
        self.assertNotEqual(expected, self.hash_of(b"CONFIG_A=y\n"))
        self.assertNotEqual(expected, self.hash_of(b"CONFIG_A=n\n# CONFIG_B is not set\n"))

    def test_the_configuration_hash_writes_the_workspace_directory_as_west_topdir(self):
        first = (b'CONFIG_DIR="/w/first/modules/crypto/tf-psa-crypto"\n'
                 b'CONFIG_TOP="/w/first"\nCONFIG_OTHER="/opt/sdk"\n')
        second = (b'CONFIG_DIR="/w/second/another/depth/modules/crypto/tf-psa-crypto"\n'
                  b'CONFIG_TOP="/w/second/another/depth"\nCONFIG_OTHER="/opt/sdk"\n')
        expected = hashlib.sha256(b'CONFIG_DIR="WEST_TOPDIR/modules/crypto/tf-psa-crypto"\n'
                                  b'CONFIG_TOP="WEST_TOPDIR"\nCONFIG_OTHER="/opt/sdk"\n').hexdigest()
        self.assertEqual(expected, self.hash_of(first, "/w/first"))
        self.assertEqual(expected, self.hash_of(second, "/w/second/another/depth/"))
        # Every value stays in the hash: another module path, a path outside the workspace or a
        # workspace that only shares a prefix changes it.
        self.assertNotEqual(expected, self.hash_of(
            first.replace(b"crypto/tf-psa-crypto", b"crypto/mbedtls"), "/w/first"))
        self.assertNotEqual(expected, self.hash_of(first.replace(b"/opt/sdk", b"/opt/other"), "/w/first"))
        self.assertNotEqual(expected, self.hash_of(first.replace(b"/w/first", b"/w/firstly"), "/w/first"))
        # Without a west workspace nothing is mapped.
        self.assertNotEqual(expected, self.hash_of(first))

    def test_a_failed_hash_stops_the_build_and_the_identity_module_is_a_configure_input(self):
        result = self.run_helper(content=None, topdir="/w")
        self.assertNotEqual(0, result.returncode)
        self.assertIn("image identity needs the hash of the configuration", result.stdout + result.stderr)
        self.assertIn("message(FATAL_ERROR", self.HELPER.read_text())
        # A change of the identity module configures the image again.
        result = self.run_helper(b"CONFIG_A=y\n", "/w")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        found = re.search(r"deps=(\S*)", result.stdout + result.stderr)
        self.assertIsNotNone(found, result.stdout + result.stderr)
        self.assertIn((ROOT / "scripts" / "firmware_identity.py").as_posix(), found.group(1).split(";"))

    def test_the_tooling_check_requires_cmake(self):
        self.assertIn("CRUX_FRAMEWORK_REQUIRE_CMAKE=1", ci_map.run("tooling-tests"))

    # The diagnostic shows the difference of what crux-firmware-identity-v2 hashes: the normalised
    # configurations with each build's own west workspace written as WEST_TOPDIR.
    def test_the_rebuild_diagnostic_prints_the_difference_of_the_mapped_configurations(self):
        checks = (ROOT / "scripts" / "ci" / "checks.toml").read_text()
        block = checks[checks.index('id = "rebuild-compare"'):]
        block = block[:block.index("[[check]]")]
        self.assertIn("firmware_identity.workspace_mapped_config", block)
        self.assertIn("firmware_identity.west_topdir", block)
        self.assertIn("difflib.unified_diff", block)


if __name__ == "__main__":
    unittest.main()
