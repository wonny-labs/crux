# SPDX-License-Identifier: Apache-2.0
"""Checks of the sntp capability (time synchronisation over SNTP): its limits, policy, configuration, build
files, sources, adapter, CI jobs, scenario and findings. Written test first, one slice at a time."""

import json
import pathlib
import re
import sys
import tempfile
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "budgets"))
sys.path.insert(0, str(ROOT / "scripts"))

import check  # noqa: E402
import check_boundary  # noqa: E402
import ci_map  # noqa: E402
import fake_crux  # noqa: E402

WORKFLOWS = ROOT / ".github" / "workflows"
BOARD = "mimxrt1060_evk@B//qspi"

REGIONS = {"FLASH", "RAM", "ITCM", "DTCM", "OCRAM", "OCRAM2", "IDT_LIST"}
APP_SRC = ROOT / "app" / "src"
APP_OS = ROOT / "app" / "os"
FRAMEWORK_SRC = ROOT / "framework" / "src"
FRAMEWORK_OS = ROOT / "framework" / "os"


def c_code(path):
    """A C file without its comments."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", pathlib.Path(path).read_text(), flags=re.S)


def includes(path):
    return re.findall(r"^\s*#\s*include\s*([<\"][^>\"]+[>\"])", c_code(path), re.M)


def code_lines(path):
    return [line.split("#", 1)[0] for line in pathlib.Path(path).read_text().splitlines()]


def conf_options(path):
    options = {}
    for line in pathlib.Path(path).read_text().splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            name, value = line.split("=", 1)
            options[name.strip()] = value.strip()
    return options


def kconfig_block(name):
    """The block of a symbol of the framework module's Kconfig (zephyr/Kconfig)."""
    text = "\n".join(code_lines(ROOT / "zephyr" / "Kconfig"))
    block = re.search(rf"^(?:menu)?config {name}\n(.*?)(?=^(?:menu)?config |^configdefault |^menu |^endmenu|^if |^endif|^source |\Z)",
                      text, re.S | re.M)
    assert block is not None, f"no config {name} in zephyr/Kconfig"
    return block.group(1)


class SntpLimits(unittest.TestCase):
    """The row is declared before the first measurement, with the margins of base to system."""

    def limits(self):
        return json.loads((ROOT / "budgets" / "limits.json").read_text())

class SntpPolicy(unittest.TestCase):
    """The policy is plain C: it includes ISO C only, so the host builds it with no Crux or
    Zephyr header, and the host test is registered next to the others."""

    ISO_C = {"<stdbool.h>", "<stddef.h>", "<stdint.h>"}

    def test_the_policy_files_exist(self):
        self.assertTrue((FRAMEWORK_SRC / "time_sync_policy.h").is_file())
        self.assertTrue((FRAMEWORK_SRC / "time_sync_policy.c").is_file())

    def test_the_policy_includes_iso_c_and_its_own_header_only(self):
        for name in ("time_sync_policy.h", "time_sync_policy.c"):
            for include in includes(FRAMEWORK_SRC / name):
                self.assertTrue(
                    include in self.ISO_C or include == '"time_sync_policy.h"', f"{name}: {include}"
                )

    def test_the_policy_names_no_crux_or_zephyr_symbol(self):
        for name in ("time_sync_policy.h", "time_sync_policy.c"):
            code = c_code(FRAMEWORK_SRC / name)
            self.assertNotRegex(code, r"\bcrux_|\bCRUX_|\bk_|\bCONFIG_|zephyr|\bsntp_", name)

    def test_the_policy_calls_no_clock_or_network_function(self):
        code = c_code(FRAMEWORK_SRC / "time_sync_policy.c")
        self.assertNotRegex(code, r"\b(time|clock_gettime|clock_settime|sys_clock_\w+|gettimeofday)\(")

    def test_the_host_build_runs_the_policy_test_with_the_strict_flags(self):
        text = "\n".join(code_lines(ROOT / "tests" / "host" / "CMakeLists.txt"))
        self.assertRegex(
            text,
            r"add_executable\(test_time_sync_policy test_time_sync_policy\.c "
            r"\.\./\.\./framework/src/time_sync_policy\.c\)",
        )
        self.assertRegex(text, r"target_compile_options\(test_time_sync_policy PRIVATE[^)]*-Werror")
        self.assertRegex(text, r"add_test\(NAME time_sync_policy COMMAND test_time_sync_policy\)")

    def test_the_host_test_covers_each_rule_and_boundary_of_the_policy(self):
        source = (ROOT / "tests" / "host" / "test_time_sync_policy.c").read_text()
        for needle in (
            "time_sync_decide", "time_sync_instant_from_sntp", "TIME_SYNC_APPLY_SET",
            "TIME_SYNC_REFUSE_RANGE", "TIME_SYNC_REFUSE_STEP", "TIME_SYNC_MARK_STALE",
            "946684799", "946684800", "4102444799", "4102444800", "1800u", "1801u",
            "0x80000000u", "0xFFFFFFFFu", "999999999u", "100 * MS", "1000 * MS",
        ):
            self.assertIn(needle, source, needle)


class SntpConfiguration(unittest.TestCase):
    CONF = ROOT / "app" / "conf" / "sntp.conf"
    SYMBOLS = {
        # symbol: (type, default, range)
        "CRUX_CONTROLLER_TIME_SERVER": ("string", '"192.168.77.1"', None),
        "CRUX_CONTROLLER_TIME_INTERVAL_S": ("int", "600", (16, 86400)),
        "CRUX_CONTROLLER_TIME_TIMEOUT_MS": ("int", "3000", (100, 30000)),
        "CRUX_CONTROLLER_TIME_STALE_AGE_S": ("int", "1800", (60, 604800)),
        "CRUX_CONTROLLER_TIME_THRESHOLD_MS": ("int", "100", (1, 10000)),
        "CRUX_CONTROLLER_TIME_MAX_STEP_MS": ("int", "1000", (1, 3600000)),
        "CRUX_CONTROLLER_TIME_STACK": ("int", "8192", (2048, 65536)),
    }

    def test_each_setting_has_its_documented_type_default_and_range(self):
        for name, (kind, default, bounds) in self.SYMBOLS.items():
            block = kconfig_block(name)
            self.assertRegex(block, rf"^\s*{kind}\b", name)
            self.assertRegex(block, rf"(?m)^\s*default {re.escape(default)}$", name)
            self.assertRegex(block, r"depends on CRUX_CONTROLLER_FRAMEWORK_TIME_SYNC\b", name)
            if bounds:
                self.assertRegex(block, rf"range {bounds[0]} {bounds[1]}\b", name)
            else:
                self.assertNotIn("range", block, name)

    def test_the_help_of_the_service_option_states_the_limits_in_words(self):
        text = " ".join(kconfig_block("CRUX_CONTROLLER_FRAMEWORK_TIME_SYNC").split())
        for needle in ("unauthenticated", "IPv4", "not persisted", "step"):
            self.assertIn(needle, text, needle)

    def test_every_setting_says_what_it_is_in_a_help_text(self):
        for name in self.SYMBOLS:
            self.assertIn("help", kconfig_block(name), name)

    def test_the_stack_setting_is_a_starting_value_that_was_not_measured(self):
        text = " ".join(kconfig_block("CRUX_CONTROLLER_TIME_STACK").split())
        self.assertIn("starting value", text)
        self.assertIn("not measured", text)

class SntpBuildFiles(unittest.TestCase):
    # The glue, the policy and the adapter are sources of the framework module's tree. For the sntp
    # configuration of app/, framework/configurations.cmake adds them to the target app, and
    # app/CMakeLists.txt includes that file inside its workload switch.
    CONFIGURATIONS = ROOT / "framework" / "configurations.cmake"

    def text(self):
        return "\n".join(code_lines(ROOT / "app" / "CMakeLists.txt"))

    def block(self):
        text = "\n".join(code_lines(self.CONFIGURATIONS))
        match = re.search(r"if\(CONFIG_CRUX_CONTROLLER_SNTP\)(.*?)endif\(\)", text, re.S)
        self.assertIsNotNone(match, "no if(CONFIG_CRUX_CONTROLLER_SNTP) block")
        return match.group(1)

    def test_the_application_links_time_for_every_step(self):
        self.assertRegex(self.text(), r"target_link_libraries\(app PRIVATE crux::time\)")

    def test_no_build_file_names_the_adapter_source_outside_the_zone(self):
        self.assertNotIn("time_sync_zephyr", self.text())

    def test_the_adapter_zone_of_the_module_holds_the_sntp_adapter(self):
        # The sntp adapter in the zone of the module, beside the adapters of the framework's health
        # supervision and its application thread.
        self.assertEqual(["app_zephyr.c", "fatal_zephyr.c", "reboot_zephyr.c", "retained_zephyr.c",
                          "storage_worker_zephyr.c", "supervisor_zephyr.c",
                          "time_sync_zephyr.c"], sorted(p.name for p in FRAMEWORK_OS.iterdir()))

class SntpPort(unittest.TestCase):
    PORT = FRAMEWORK_SRC / "time_sync_port.h"

    def test_the_port_includes_iso_c_and_the_policy_header_only(self):
        for name in includes(self.PORT):
            self.assertIn(name, ("<stdint.h>", "<stddef.h>", "<stdbool.h>", '"time_sync_policy.h"'), name)

    def test_the_port_declares_the_query_the_sleep_and_the_thread_start(self):
        text = c_code(self.PORT)
        for needle in (
            "time_sync_port_query(", "time_sync_port_sleep_ms(", "time_sync_port_start(",
            "TIME_SYNC_PORT_OK", "TIME_SYNC_PORT_ERROR",
        ):
            self.assertIn(needle, text, needle)

    def test_the_port_names_no_zephyr_or_sntp_or_crux_symbol(self):
        self.assertNotRegex(c_code(self.PORT), r"\bk_|\bsntp_|\bcrux_|\bCRUX_|\bCONFIG_|zephyr")


class SntpAdapter(unittest.TestCase):
    ADAPTER = FRAMEWORK_OS / "time_sync_zephyr.c"

    def test_it_includes_the_two_zephyr_headers_of_the_zone_and_the_port_by_relative_paths(self):
        found = includes(self.ADAPTER)
        self.assertIn("<zephyr/kernel.h>", found)
        self.assertIn("<zephyr/net/sntp.h>", found)
        self.assertIn('"../src/time_sync_port.h"', found)
        self.assertIn('"../src/time_sync_policy.h"', found)

    def test_it_includes_no_socket_posix_or_crux_header(self):
        for name in includes(self.ADAPTER):
            self.assertNotIn("socket", name, name)
            self.assertNotIn("crux", name, name)
            self.assertFalse(name.startswith("<sys/") or name.startswith("<netinet") or
                             name.startswith("<arpa") or name == "<netdb.h>", name)
            self.assertTrue(
                name in ("<errno.h>", "<stdint.h>", "<stdbool.h>", "<stddef.h>", "<zephyr/kernel.h>",
                         "<zephyr/net/sntp.h>") or name.startswith('"../src/'),
                name,
            )

    def test_it_queries_through_sntp_simple_only(self):
        code = c_code(self.ADAPTER)
        self.assertEqual(1, len(re.findall(r"\bsntp_simple\(", code)))
        for forbidden in ("sntp_init", "sntp_query", "sntp_close", "sntp_recv_response",
                          "sntp_simple_addr", "sntp_init_async", "sockaddr", "zsock_"):
            self.assertNotIn(forbidden, code, forbidden)

    def test_it_maps_the_library_errors_to_the_four_results(self):
        code = c_code(self.ADAPTER)
        self.assertIn("-ETIMEDOUT", code)
        self.assertIn("-EBUSY", code)
        for name in ("TIME_SYNC_SAMPLE_OK", "TIME_SYNC_SAMPLE_TIMEOUT",
                     "TIME_SYNC_SAMPLE_KISS_OF_DEATH", "TIME_SYNC_SAMPLE_ERROR"):
            self.assertIn(name, code, name)

    def test_it_converts_the_answer_with_the_policys_function_and_never_writes_a_clock(self):
        code = c_code(self.ADAPTER)
        self.assertIn("time_sync_instant_from_sntp(", code)
        for forbidden in ("sys_clock_settime", "clock_settime", "settimeofday", "crux_realtime"):
            self.assertNotIn(forbidden, code, forbidden)

    def test_the_thread_is_low_priority_and_its_stack_comes_from_the_product_option(self):
        code = c_code(self.ADAPTER)
        self.assertRegex(code, r"#ifdef CONFIG_CRUX_CONTROLLER_TIME_STACK")
        self.assertRegex(code, r"#define TIME_SYNC_STACK_BYTES CONFIG_CRUX_CONTROLLER_TIME_STACK")
        self.assertRegex(code, r"#define TIME_SYNC_THREAD_PRIORITY 10\b")
        self.assertRegex(code, r"BUILD_ASSERT\(CONFIG_NUM_PREEMPT_PRIORITIES > TIME_SYNC_THREAD_PRIORITY")
        self.assertIn("k_thread_create", code)
        self.assertIn("K_THREAD_STACK_DEFINE", code)
        # The workload threads run at 5, so this one is later in the scheduler's order.
        self.assertIn("workload", self.ADAPTER.read_text().lower())

    def test_it_sleeps_with_the_kernel_not_with_a_busy_loop(self):
        code = c_code(self.ADAPTER)
        self.assertIn("k_sleep(", code)
        self.assertNotIn("k_busy_wait", code)

    def test_it_says_which_zephyr_revision_it_read_and_that_the_pinned_one_differs_only_in_async(self):
        text = " ".join(self.ADAPTER.read_text().split())
        self.assertIn("v4.4.0", text)
        self.assertIn("v4.4.2", text)
        self.assertIn("sntp_close_async", text)
        # The pin moved to Zephyr v4.5.0, so the comment also says what it re-read there.
        self.assertIn("v4.5.0", text)
        self.assertIn("sntp_simple.c and the functions of sntp.h are unchanged", text)

    def test_the_adapter_zone_still_includes_nothing_outside_its_allow_list(self):
        violations = check_boundary.check(ROOT, None)
        self.assertEqual([], [v for v in violations if "time_sync" in str(v)])


class SntpSources(unittest.TestCase):
    GLUE = FRAMEWORK_SRC / "time_sync.c"
    HEADER = FRAMEWORK_SRC / "time_sync.h"
    AUTHORITY_CALLS = (
        "crux_realtime_set", "crux_realtime_set_synchronized", "crux_realtime_adopt",
        "crux_realtime_invalidate",
    )

    def test_the_glue_files_exist(self):
        self.assertTrue(self.GLUE.is_file())
        self.assertTrue(self.HEADER.is_file())

    def test_the_glue_includes_public_crux_headers_its_own_headers_and_iso_c_only(self):
        allowed = {
            "<stdbool.h>", "<stddef.h>", "<stdint.h>", "<stdio.h>", "<crux/logging.h>",
            "<crux/status.h>", "<crux/time.h>", "<crux/time_authority.h>", '"time_sync.h"',
            '"time_sync_policy.h"', '"time_sync_port.h"',
            # The security event of a step of the wall time, in the framework module only
            # (specification section 6.2).
            "<crux/security_event.h>", '"framework_events.h"',
        }
        for path in (self.GLUE, self.HEADER):
            for include in includes(path):
                self.assertIn(include, allowed, f"{path.name}: {include}")
        for needed in ("<crux/time.h>", "<crux/time_authority.h>", "<crux/logging.h>"):
            self.assertIn(needed, includes(self.GLUE))

    def test_the_glue_header_declares_init_poll_and_start(self):
        header = c_code(self.HEADER)
        for needle in ("time_sync_init(void)", "time_sync_poll(void)", "time_sync_start(void)"):
            self.assertIn(needle, header, needle)

    def test_the_glue_header_includes_no_zephyr_header(self):
        self.assertFalse([n for n in includes(self.HEADER) if "zephyr" in n])

    def test_the_glue_is_the_only_caller_of_the_time_authority_in_the_image(self):
        callers = {name: [] for name in self.AUTHORITY_CALLS}
        for tree in ("app", "workload", "framework", "include"):
            for path in sorted((ROOT / tree).rglob("*")):
                if path.suffix not in (".c", ".h"):
                    continue
                code = c_code(path)
                for name in self.AUTHORITY_CALLS:
                    if re.search(rf"\b{name}\s*\(", code):
                        callers[name].append(path.relative_to(ROOT).as_posix())
        self.assertEqual(["framework/src/time_sync.c"], callers["crux_realtime_set"])
        self.assertEqual(["framework/src/time_sync.c"], callers["crux_realtime_set_synchronized"])
        self.assertEqual([], callers["crux_realtime_adopt"])
        self.assertEqual([], callers["crux_realtime_invalidate"])

    def test_no_file_of_the_image_sets_the_native_clock(self):
        for tree in ("app", "workload", "framework", "include"):
            for path in sorted((ROOT / tree).rglob("*")):
                if path.suffix not in (".c", ".h"):
                    continue
                code = c_code(path)
                for forbidden in ("sys_clock_settime", "clock_settime", "settimeofday", "stime"):
                    self.assertNotRegex(code, rf"\b{forbidden}\s*\(", f"{path.relative_to(ROOT)}: {forbidden}")

    def test_the_glue_sets_with_source_external_and_synchronised_in_one_call(self):
        code = c_code(self.GLUE)
        self.assertEqual(1, len(re.findall(r"\bcrux_realtime_set\s*\(", code)))
        self.assertRegex(code, r"crux_realtime_set\(&\w+,\s*CRUX_REALTIME_SOURCE_EXTERNAL,\s*true\)")
        self.assertEqual(1, len(re.findall(r"\bcrux_realtime_set_synchronized\s*\(\s*false\s*\)", code)))
        self.assertNotRegex(code, r"crux_realtime_set_synchronized\s*\(\s*true")
        for forbidden in ("crux_realtime_adopt", "crux_realtime_invalidate", "CRUX_REALTIME_SOURCE_MANUAL",
                          "CRUX_REALTIME_SOURCE_RTC", "CRUX_REALTIME_SOURCE_UNKNOWN"):
            self.assertNotIn(forbidden, code, forbidden)

    def test_the_glue_initialises_the_realtime_provider_once_before_it_reads_or_writes(self):
        code = c_code(self.GLUE)
        self.assertEqual(1, len(re.findall(r"\bcrux_realtime_init\s*\(", code)))
        self.assertLess(code.index("crux_realtime_init("), code.index("crux_realtime_get_snapshot("))
        self.assertLess(code.index("crux_realtime_init("), code.index("crux_realtime_set("))

    def test_the_glue_reads_one_snapshot_after_the_query_and_decides_with_the_policy(self):
        code = c_code(self.GLUE)
        poll = code[code.index("void time_sync_poll(void)"):]
        query = poll.index("time_sync_port_query(")
        snapshot = poll.index("crux_realtime_get_snapshot(")
        decide = poll.index("time_sync_decide(")
        write = poll.index("crux_realtime_set(")
        self.assertLess(query, snapshot)
        self.assertLess(snapshot, decide)
        self.assertLess(decide, write)
        self.assertEqual(1, poll.count("crux_realtime_get_snapshot("))
        self.assertNotRegex(code, r"\bcrux_realtime_now\s*\(")

    def test_the_glue_sets_only_on_the_apply_set_action(self):
        code = c_code(self.GLUE)
        poll = code[code.index("void time_sync_poll(void)"):]
        guard = poll.rindex("TIME_SYNC_APPLY_SET", 0, poll.index("crux_realtime_set("))
        self.assertLess(guard, poll.index("crux_realtime_set("))
        self.assertIn("decision.clear_synchronized", poll)

    def test_a_failed_native_write_is_reported_and_the_clock_is_left_invalid_for_a_retry(self):
        code = c_code(self.GLUE)
        for needle in ("time set failed", "time is not valid", "retry"):
            self.assertIn(needle, code, needle)
        text = " ".join((self.GLUE).read_text().split())
        self.assertIn("clears validity and synchronisation", text)

    def test_the_glue_logs_through_crux_logging_under_one_tag_with_one_writer(self):
        code = c_code(self.GLUE)
        self.assertNotRegex(code, r"\bprintk\b|\bprintf\(")
        self.assertEqual(1, len(re.findall(r"\bcrux_log_write\(", code)))
        self.assertEqual({'"time"'}, set(re.findall(r'"time"', code)))

    def test_the_policy_range_is_asserted_against_crux_time_at_build_time(self):
        code = c_code(self.GLUE)
        for pair in (
            ("TIME_SYNC_MIN_UNIX_SECONDS", "CRUX_TIME_MIN_UNIX_SECONDS"),
            ("TIME_SYNC_MAX_UNIX_SECONDS_EXCLUSIVE", "CRUX_TIME_MAX_UNIX_SECONDS_EXCLUSIVE"),
        ):
            self.assertRegex(code, rf"_Static_assert\(\s*{pair[0]}\s*==\s*{pair[1]}\b")

    def test_the_policy_result_codes_are_the_only_source_of_the_decision(self):
        code = c_code(self.GLUE)
        for needle in ("time_sync_decide(", "time_sync_decision_level(", "time_sync_action_name(",
                       "time_sync_reason_name("):
            self.assertIn(needle, code, needle)

    def test_the_glue_checks_the_settings_against_each_other_at_build_time(self):
        code = c_code(self.GLUE)
        self.assertRegex(code, r"_Static_assert\(CONFIG_CRUX_CONTROLLER_TIME_THRESHOLD_MS\s*<=\s*"
                               r"CONFIG_CRUX_CONTROLLER_TIME_MAX_STEP_MS")
        self.assertRegex(code, r"_Static_assert\(CONFIG_CRUX_CONTROLLER_TIME_STALE_AGE_S\s*>\s*"
                               r"CONFIG_CRUX_CONTROLLER_TIME_INTERVAL_S")
        self.assertRegex(code, r"_Static_assert\(\(?[^;]*CONFIG_CRUX_CONTROLLER_TIME_TIMEOUT_MS[^;]*"
                               r"CONFIG_CRUX_CONTROLLER_TIME_INTERVAL_S")

    def test_the_glue_uses_the_product_settings_and_no_literal_server(self):
        code = c_code(self.GLUE)
        for name in ("CONFIG_CRUX_CONTROLLER_TIME_SERVER", "CONFIG_CRUX_CONTROLLER_TIME_INTERVAL_S",
                     "CONFIG_CRUX_CONTROLLER_TIME_TIMEOUT_MS", "CONFIG_CRUX_CONTROLLER_TIME_STALE_AGE_S",
                     "CONFIG_CRUX_CONTROLLER_TIME_THRESHOLD_MS", "CONFIG_CRUX_CONTROLLER_TIME_MAX_STEP_MS"):
            self.assertIn(name, code, name)
        self.assertNotRegex(code, r"\d+\.\d+\.\d+\.\d+")

    def test_the_glue_and_its_header_pass_the_boundary_check_against_a_crux_that_publishes_time(self):
        # The headers come from tests/tooling/fake_crux.py, which also lists the Access and web headers
        # that the composition zone of the management capability includes, so this fixture publishes them too.
        with tempfile.TemporaryDirectory() as directory:
            crux = fake_crux.publish(directory)
            self.assertEqual([], check_boundary.check(ROOT, crux))

    def test_the_zone_allow_lists_are_unchanged_by_this_step(self):
        self.assertLessEqual({"zephyr/kernel.h", "zephyr/net/sntp.h"},
                             set(check_boundary.FRAMEWORK_OS_ZEPHYR_HEADERS))
        self.assertEqual(
            frozenset({"zephyr/fs/fs.h", "zephyr/devicetree.h", "zephyr/net/tls_credentials.h"}),
            check_boundary.COMPOSITION_ZEPHYR_HEADERS)
        self.assertEqual(["app/src", "include", "framework/src", "framework/compose", "framework/os",
                          # Added with the fixture application (delivery stage 3); the zone
                          # allow-lists above stay as they were. The application template
                          # (delivery stage 4) adds a rule and no zone header.
                          "tests/framework/fixture", "template"],
                         [rule.directory for rule in check_boundary.RULES])

    def test_the_sntp_header_still_fails_outside_the_adapter_zone(self):
        for tree in ("app/src", "framework/src", "framework/compose", "include"):
            with tempfile.TemporaryDirectory() as directory:
                path = pathlib.Path(directory) / tree / "x.c"
                path.parent.mkdir(parents=True)
                path.write_text("#include <zephyr/net/sntp.h>\n")
                found = check_boundary.check(directory)
                self.assertEqual(["zephyr/net/sntp.h"], [v.include for v in found], tree)


class SntpScenario(unittest.TestCase):
    DIRECTORY = ROOT / "tests" / "native_sim" / "sntp"
    CASES = (
        "first_sync", "kiss_of_death", "late_answer", "out_of_range",
        "step_refused_then_resync", "correction_and_threshold", "stale_after_silence",
    )

    def scenarios(self):
        return yaml.safe_load((self.DIRECTORY / "testcase.yaml").read_text())

    def source(self):
        return (self.DIRECTORY / "src" / "test_sntp.c").read_text()

@ci_map.needs_tomllib
class SntpWorkflows(unittest.TestCase):
    """A job of a workflow runs the checks of the job of the same name in scripts/ci/checks.toml."""

    def ci(self):
        return yaml.safe_load((WORKFLOWS / "ci.yml").read_text())

    def commands(self, job):
        return ci_map.commands(job)

    def budget_rows(self):
        return ci_map.budget_rows()

class SntpFindings(unittest.TestCase):
    NOTE = ROOT / "docs" / "findings" / "s5-time-synchronisation.md"

    def words(self, path=None):
        return " ".join((path or self.NOTE).read_text().split())

    def test_the_findings_note_exists_and_uses_the_three_labels(self):
        text = self.NOTE.read_text()
        for label in ("Measured", "Inferred", "Open"):
            self.assertIn(label, text)

    def test_the_note_says_nothing_ran_on_a_board_and_names_the_pinned_revision(self):
        text = self.words()
        self.assertIn("Nothing ran on a board", text)
        self.assertIn("37c92b18b44b7dfb95c2109f036f23d00f05cb4c", text)

    def test_the_note_states_each_rule_of_the_policy(self):
        text = self.words()
        for needle in (
            "outside 2000-01-01 to 2100-01-01", "never sets", "counts as a failure",
            "strictly", "marked not synchronised once", "any in-range answer",
            "below the correction threshold", "up to and including the maximum step",
            "refused", "synchronisation is lost", "the next in-range answer",
            "a failed query at boot sets nothing",
        ):
            self.assertIn(needle, text, needle)

    def test_the_note_lists_every_default_and_what_it_is(self):
        text = self.words()
        for needle in (
            "192.168.77.1", "600 s", "3000 ms", "1800 s", "100 ms", "1000 ms", "8192",
            "starting value", "not measured",
        ):
            self.assertIn(needle, text, needle)

    def test_the_note_records_the_limits_the_owner_has_to_know(self):
        text = self.words()
        for needle in (
            "unauthenticated", "a rogue server", "can move the clock", "accepted limitation",
            "step, not a slew", "nothing persists time", "no RTC", "not valid after a reset",
            "path delay is not compensated",
        ):
            self.assertIn(needle, text, needle)

    def test_the_note_states_the_event_wall_clock_consequence(self):
        text = self.words()
        for needle in ("monotonic time", "snapshot", "seq", "up", "before the first set",
                       "across a step", "shifted"):
            self.assertIn(needle, text, needle)

    # Approved behaviour change: the note no longer cites a private consult. It states the question
    # and the answer neutrally and points at the Crux Time contract that supports each duty.
    def test_the_note_states_the_four_duties_as_a_question_and_answer_and_where_each_is_met(self):
        text = self.words()
        self.assertNotIn("consult", text)
        self.assertIn("The question was whether a product thread may call `crux_realtime_set`", text)
        self.assertIn("not a Crux decision", text)
        self.assertIn("docs/time-contract.md", text)
        for needle in ("staleness is the product's", "write failure", "one writer of the native clock",
                       "events"):
            self.assertIn(needle, text, needle)

    def test_the_note_names_the_scenario_cases_and_what_they_cannot_show(self):
        text = self.words()
        for needle in ("failed native write", "first_sync", "kiss_of_death", "late_answer",
                       "out_of_range", "step_refused_then_resync", "correction_and_threshold",
                       "stale_after_silence", "v4.4.0", "v4.4.2"):
            self.assertIn(needle, text, needle)

    # Approved behaviour change: CI ran at the merge commit of sntp and its results were read from the job
    # logs, so the rows that said "not yet known" now record them, with the revision and the source. The
    # claim about the board and the real server stays open.
    def test_the_note_records_the_ci_results_with_their_revision_and_source(self):
        text = self.NOTE.read_text()
        words = " ".join(text.split())
        self.assertIn("**Recorded**", text)
        self.assertIn("29a2d8f", words)
        self.assertIn("read from the GitHub job logs", words)
        self.assertNotIn("not yet known", text)
        for claim in ("CI job \"S5 build", "CI job \"Budget S5", "CI job \"S1 (native_sim"):
            line = next(line for line in text.splitlines() if claim in line)
            self.assertIn("Recorded", line)
        budget = next(line for line in text.splitlines() if "CI job \"Budget S5" in line)
        self.assertIn("105908", budget)
        self.assertIn("80876", budget)
        scenarios = next(line for line in text.splitlines() if "CI job \"S1 (native_sim" in line)
        self.assertIn("31 of 31", scenarios)
        self.assertIn("seven", scenarios)

    def test_the_note_keeps_its_real_server_and_board_row_open(self):
        line = next(line for line in self.NOTE.read_text().splitlines() if "A query to a real server" in line)
        self.assertIn("not run", line)
        self.assertIn("Open", line)

    def test_the_note_has_no_line_counts_and_no_machine_paths(self):
        text = self.NOTE.read_text()
        self.assertNotIn("wc -l", text)
        self.assertNotRegex(text, r"/Users/|/home/")

    # Approved behaviour change: the board column left the README for the status page, the roadmap, and the
    # findings links for the findings index; the README keeps one row per capability.
    def test_the_roadmap_lists_sntp_as_built_and_never_run_on_a_board(self):
        readme = (ROOT / "README.md").read_text()
        self.assertRegex(readme, r"(?m)^\|[^|\n]*SNTP[^|\n]*\|\s*`sntp`\s*\|")
        roadmap = (ROOT / "docs" / "roadmap.md").read_text()
        row = re.search(r"^\|\s*`sntp`\s*\|.*$", roadmap, re.M)
        self.assertIsNotNone(row)
        self.assertIn("not run", row.group(0))
        self.assertIn("s5-time-synchronisation.md", (ROOT / "docs" / "findings" / "README.md").read_text())
        self.assertIn("No `minimal`, `workload`-only, `file`, `system`, `sntp`, `management` or `base` image has run on a board.",
                      " ".join(roadmap.split()))

    def test_the_changelog_names_sntp_and_its_limits(self):
        text = " ".join((ROOT / "CHANGELOG.md").read_text().split())
        self.assertIn("sntp", text)
        self.assertIn("SNTP", text)
        self.assertIn("unauthenticated", text)

    def test_the_contributing_guide_lists_sntp_where_it_lists_the_steps_and_jobs(self):
        text = (ROOT / "CONTRIBUTING.md").read_text()
        words = " ".join(text.split())
        self.assertIn("`file`, `system`, `sntp`, `management` and `base` are built in CI", words)
        self.assertIn("`sntp build`", text)
        self.assertIn("`Budget` for `minimal` to `base`:", text)

    def test_the_manifest_pins_the_approved_commit(self):
        manifest = (ROOT / "west.yml").read_text()
        self.assertIn("revision: cb0c0847a86563d5d713f5d617a617cc68c7ddf0", manifest)


if __name__ == "__main__":
    unittest.main()
