# SPDX-License-Identifier: Apache-2.0
"""What Crux itself supplies to the update agent on Zephyr, so that a product writes only its key port
(docs/update-agent-contract.md, "What a composition provides").

The real port definitions run over stand-ins for the targets that Zephyr supplies, and the tests read
which sources they build: one progress port, with or without the update commands, and one report of a
damaged security counter store, over the security events or the Zephyr log. A second definition of a
port would not link, because Zephyr's link takes every object of these libraries. The log report and the
module record of the update commands are also compiled against stand-ins for Zephyr's headers. No Zephyr
build runs here.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
AGENT = ROOT / "components/update_agent"
MANAGEMENT = AGENT / "management"
KCONFIG = (ROOT / "zephyr/Kconfig").read_text()
CMAKE = shutil.which("cmake")
CC = os.environ.get("CC", "cc")

PROJECT = f"""cmake_minimum_required(VERSION 3.28)
project(update_agent_ports LANGUAGES C)
foreach(name IN ITEMS crux_image_state_api crux_image_state_zephyr zephyr_interface MCUBOOT_BOOTUTIL
        crux_service_priority_placement crux_cli_api)
    add_library(${{name}} INTERFACE)
endforeach()
add_library(crux::image_state ALIAS crux_image_state_api)
foreach(name IN ITEMS file_service access security_event cli_zephyr base)
    add_library(stand_in_${{name}} INTERFACE)
    add_library(crux::${{name}} ALIAS stand_in_${{name}})
endforeach()
add_custom_target(zephyr_generated_headers)
function(zephyr_append_cmake_library)
endfunction()
set(CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS y)
@CONFIG@
add_subdirectory("{AGENT}/ports/zephyr" update_agent)
set(libraries crux_update_agent_zephyr)
if(CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT)
    add_subdirectory("{MANAGEMENT}/ports/zephyr" management)
    list(APPEND libraries crux_update_agent_management_zephyr)
endif()
foreach(library IN LISTS libraries)
    get_target_property(sources ${{library}} SOURCES)
    get_target_property(links ${{library}} LINK_LIBRARIES)
    message(STATUS "sources of ${{library}}: ${{sources}}")
    message(STATUS "links of ${{library}}: ${{links}}")
endforeach()
"""
PROGRESS = "update_agent_progress.c"
COMMANDS_PROGRESS = "update_agent_management_progress.c"
EVENT_REPORT = "update_agent_security_events.c"
LOG_REPORT = "update_agent_counter_log.c"
COUNTER = "CRUX_UPDATE_AGENT_COUNTER"
REPORT = "CRUX_UPDATE_AGENT_COUNTER_REPORT"
COMMANDS = "CRUX_UPDATE_AGENT_MANAGEMENT"
EVENTS = "CRUX_SECURITY_EVENT"


def kconfig_entry(symbol):
    return re.search(rf"^config {symbol}\n((?:[ \t]+.*\n|\n)+)", KCONFIG, re.M).group(1)


@unittest.skipUnless(CMAKE, "cmake is not installed")
class Selection(unittest.TestCase):
    def configure(self, *symbols):
        """The source names of each library, and the text of its links."""
        config = "\n".join(f"set(CONFIG_{symbol} y)" for symbol in symbols)
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "CMakeLists.txt").write_text(PROJECT.replace("@CONFIG@", config))
            result = subprocess.run([CMAKE, "-S", folder, "-B", f"{folder}/build"],
                                    capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        sources = {library: {Path(name).name for name in names.split(";")} for library, names in
                   re.findall(r"sources of (\w+): (.*)", result.stdout)}
        links = dict(re.findall(r"links of (\w+): (.*)", result.stdout))
        return sources, links

    def test_an_image_has_one_progress_port(self):
        for symbols in ((), (COUNTER, REPORT), (COUNTER, REPORT, EVENTS)):
            with self.subTest(symbols=symbols):
                sources, links = self.configure(*symbols)
                self.assertIn(PROGRESS, sources["crux_update_agent_zephyr"])
                self.assertIn("crux_service_priority_placement", links["crux_update_agent_zephyr"])
        sources, links = self.configure(COMMANDS, EVENTS)
        self.assertNotIn(PROGRESS, sources["crux_update_agent_zephyr"])
        self.assertIn(COMMANDS_PROGRESS, sources["crux_update_agent_management_zephyr"])
        self.assertIn("crux_service_priority_placement", links["crux_update_agent_management_zephyr"])

    def test_a_damaged_counter_store_is_an_event_or_a_log_line(self):
        for symbols, expected in ((((COUNTER, REPORT, EVENTS)), {EVENT_REPORT}),
                                  (((COUNTER, REPORT, EVENTS, COMMANDS)), {EVENT_REPORT}),
                                  (((COUNTER, REPORT)), {LOG_REPORT}),
                                  # A test application that reports for itself, and no counter check.
                                  (((COUNTER, EVENTS)), set()), (((COUNTER,)), set()),
                                  (((EVENTS,)), set()), ((), set())):
            with self.subTest(symbols=symbols):
                sources, links = self.configure(*symbols)
                self.assertEqual(sources["crux_update_agent_zephyr"] & {EVENT_REPORT, LOG_REPORT},
                                 expected)
                self.assertEqual("crux::security_event" in links["crux_update_agent_zephyr"],
                                 expected == {EVENT_REPORT})

    def test_the_commands_bring_their_module_record(self):
        sources, links = self.configure(COMMANDS, EVENTS)
        self.assertIn("update_agent_cli_record.c", sources["crux_update_agent_management_zephyr"])
        self.assertIn("crux::cli_zephyr", links["crux_update_agent_management_zephyr"])


class ReportOption(unittest.TestCase):
    def test_a_product_cannot_turn_the_report_off(self):
        """On by default, and with a prompt only in a ztest application."""
        attributes = kconfig_entry(REPORT).split("\thelp\n")[0]
        self.assertRegex(attributes, r"\tbool \"[^\"]+\" if ZTEST\n")
        self.assertRegex(attributes, r"\tdefault y\n")
        self.assertEqual(re.findall(r"depends on (.*)", attributes), [COUNTER])


LOG_HEADER = """
#include <stdio.h>
#define LOG_LEVEL_ERR 1
#define LOG_MODULE_REGISTER(name, level) static const char *const log_name = #name
#define LOG_ERR(...) (printf("<err> %s: ", log_name), printf(__VA_ARGS__), printf("\\n"))
"""
LOG_MAIN = """
#include "update_agent_port.h"
int main(void)
{
    crux_update_port_counter_corrupt(true, 7u);
    crux_update_port_counter_corrupt(false, 0u);
    return 0;
}
"""


class LogReport(unittest.TestCase):
    def test_each_case_is_one_error_line_that_says_what_happened(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path / "zephyr/logging").mkdir(parents=True)
            (path / "zephyr/logging/log.h").write_text(LOG_HEADER)
            (path / "main.c").write_text(LOG_MAIN)
            result = subprocess.run(
                [CC, "-std=c17", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-I", folder,
                 *[arg for name in ("components/update_agent/src", "components/update_agent/include",
                                    "components/image_state/include") for arg in ("-I", str(ROOT / name))],
                 str(path / "main.c"), str(AGENT / "ports/zephyr" / LOG_REPORT), "-o", str(path / "run")],
                capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            output = subprocess.run([str(path / "run")], capture_output=True, text=True, check=True).stdout
        lines = output.splitlines()
        self.assertEqual(len(lines), 2, output)
        for line in lines:
            self.assertTrue(line.startswith("<err> crux_update_agent: "), line)
            self.assertIn("security counter store", line)
        self.assertIn("running image's counter is used", lines[0])
        self.assertIn("update refused", lines[1])


RECORD_HEADER = """
#include <crux/cli.h>
#define CRUX_CLI_MODULE(id, table)                                                                 \\
    _Static_assert(sizeof(table) / sizeof((table)[0]) == 5, "the record has every command");       \\
    const char *const record_id = #id;                                                             \\
    const crux_cli_command_t *const record_table = (table);                                        \\
    const size_t record_count = sizeof(table) / sizeof((table)[0])
"""


class ModuleRecord(unittest.TestCase):
    def test_the_record_names_the_whole_table_of_the_accessor(self):
        """Compiles the real record and the real table, and compares the record with the accessor."""
        main = """
#include <crux/update_agent_cli.h>
extern const char *const record_id;
extern const crux_cli_command_t *const record_table;
extern const size_t record_count;
#include <stdio.h>
int main(void)
{
    size_t count = 0;
    const crux_cli_command_t *table = crux_update_agent_cli_commands(&count);
    printf("%s %d %zu\\n", record_id, table == record_table, count == record_count ? count : 0u);
    return 0;
}
"""
        # The handlers' callees, which this test does not call.
        stubs = """
#define STUB(name) void name(void); void name(void) {}
STUB(crux_access_check) STUB(crux_access_session_origin) STUB(crux_access_session_user)
STUB(crux_cli_session) STUB(crux_cli_write) STUB(crux_update_acknowledge) STUB(crux_update_begin)
STUB(crux_update_cancel) STUB(crux_update_confirm) STUB(crux_update_management_port_event)
STUB(crux_update_status_get) STUB(update_file_source_checked) STUB(update_file_source_close)
STUB(update_file_source_open) STUB(update_file_source_write_failed)
"""
        includes = [MANAGEMENT / "include", MANAGEMENT / "src", AGENT / "include", AGENT / "src",
                    *[ROOT / "components" / name / "include"
                      for name in ("image_state", "cli", "access", "file_service", "file", "base")]]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            (path / "crux").mkdir()
            (path / "crux/cli_zephyr.h").write_text(RECORD_HEADER)
            (path / "main.c").write_text(main)
            (path / "stubs.c").write_text(stubs)
            result = subprocess.run(
                [CC, "-std=c17", "-Wall", "-Wextra", "-I", folder,
                 *[arg for name in includes for arg in ("-I", str(name))],
                 *[str(name) for name in (path / "main.c", path / "stubs.c",
                                          MANAGEMENT / "src/update_agent_cli.c",
                                          MANAGEMENT / "ports/zephyr/update_agent_cli_record.c")],
                 "-o", str(path / "run")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            output = subprocess.run([str(path / "run")], capture_output=True, text=True, check=True).stdout
        self.assertEqual(output, "crux_update_agent 1 5\n")


if __name__ == "__main__":
    unittest.main()
