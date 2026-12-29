# SPDX-License-Identifier: Apache-2.0
"""The native-free consumer check rejects a consumer that links the service thread progress composition target.

`crux::service_priority_zephyr` is a composition interface (Experimental): it publishes the identifiers of the
Crux service threads and the registration of a product's progress function, for the platform composition that
owns the watchdog. These checks configure small CMake projects on the host with the real guard
(cmake/CruxConsumerBoundary.cmake) and the real definition of the target, taken from
components/service_priority/CMakeLists.txt, without a Zephyr SDK. The same projects configure cleanly against
weakened copies of the guard, so a passing rejection is not vacuous. Rule 2 of docs/composition-interfaces.md
is checked too: the target must not link the STATIC provider library, which the module appends to the link.
The header itself is checked for what rule 5 allows.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
CMAKE = shutil.which("cmake")
GUARD = REPO / "cmake/CruxConsumerBoundary.cmake"
COMPONENT = REPO / "components/service_priority"
COMPONENT_CMAKE = COMPONENT / "CMakeLists.txt"
HEADER = COMPONENT / "ports/zephyr/include/crux/service_priority_zephyr.h"
REJECTION = "native consumer requirement"

_FUNCTION = re.search(r"function\(crux_service_priority_zephyr_composition\).*?endfunction\(\)",
                      COMPONENT_CMAKE.read_text(), re.S)

PROJECT = f"""cmake_minimum_required(VERSION 3.28)
project(probe LANGUAGES C)
include("@GUARD@")
set(CRUX_SERVICE_PRIORITY_COMPONENT_DIR "{COMPONENT}")
add_library(crux_base INTERFACE)
target_include_directories(crux_base INTERFACE "{REPO}/components/base/include")
add_library(crux::base ALIAS crux_base)
{_FUNCTION.group(0) if _FUNCTION else ""}
crux_service_priority_zephyr_composition()
file(WRITE "${{CMAKE_BINARY_DIR}}/main.c" "int main(void) {{ return 0; }}\\n")
"""

SCENARIOS = {
    "a direct link of a consumer": """add_executable(app "${CMAKE_BINARY_DIR}/main.c")
target_link_libraries(app PRIVATE crux::service_priority_zephyr)
crux_assert_portable_consumer(app)
""",
    "the usage check of the target itself": "crux_assert_portable_usage(crux::service_priority_zephyr)\n",
    "a transitive wrapper": """add_library(product_supervisor INTERFACE)
target_link_libraries(product_supervisor INTERFACE crux::service_priority_zephyr)
add_library(product::supervisor ALIAS product_supervisor)
add_executable(app "${CMAKE_BINARY_DIR}/main.c")
target_link_libraries(app PRIVATE product::supervisor)
crux_assert_portable_usage(product::supervisor)
""",
}
# Base alone must pass, so the rejection is about the composition target.
PORTABLE_CONSUMER = """add_executable(app "${CMAKE_BINARY_DIR}/main.c")
target_link_libraries(app PRIVATE crux::base)
crux_assert_portable_consumer(app)
"""


def weaken_demoting_the_error(text):
    return text.replace('message(FATAL_ERROR "native consumer requirement',
                        'message(STATUS "native consumer requirement')


def weaken_dropping_the_zephyr_patterns(text):
    text = text.replace("(zephyr|boards?|soc|", "(boards?|soc|")
    return text.replace('               OR lower MATCHES "(^|/)components/[^/]+/(src|ports|host|zephyr|tests?)(/|$)"\n', "")


WEAKENINGS = {"the error is demoted to a status line": weaken_demoting_the_error,
              "the Zephyr name and port directory patterns are dropped": weaken_dropping_the_zephyr_patterns}


@unittest.skipUnless(CMAKE and _FUNCTION, "CMake and the target definition are required")
class CompositionTargetIsRejected(unittest.TestCase):
    def configure(self, body, guard=GUARD):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "CMakeLists.txt").write_text(PROJECT.replace("@GUARD@", str(guard)) + body)
            result = subprocess.run([CMAKE, "-S", str(root), "-B", str(root / "build")],
                                    capture_output=True, text=True)
        return result, result.stdout + result.stderr

    def test_the_mock_carries_the_real_definition_of_the_target(self):
        result, output = self.configure("")
        self.assertEqual(result.returncode, 0, output)
        for needle in ("ports/zephyr/include", "INTERFACE crux::base"):
            self.assertIn(needle, _FUNCTION.group(0))

    def test_a_portable_consumer_of_base_passes(self):
        result, output = self.configure(PORTABLE_CONSUMER)
        self.assertEqual(result.returncode, 0, output)
        self.assertNotIn(REJECTION, output)

    def test_the_guard_rejects_every_use_of_the_composition_target(self):
        for name, body in SCENARIOS.items():
            with self.subTest(scenario=name):
                result, output = self.configure(body)
                self.assertNotEqual(result.returncode, 0, output)
                self.assertIn(REJECTION, output)
                self.assertRegex(output, r"service_priority_zephyr|components/service_priority/ports/zephyr")

    def test_the_rejection_can_fail_against_a_weakened_guard(self):
        original = GUARD.read_text()
        for weakening, transform in WEAKENINGS.items():
            weakened = transform(original)
            self.assertNotEqual(weakened, original, "the weakening changed nothing: " + weakening)
            with tempfile.TemporaryDirectory() as temporary:
                guard = Path(temporary) / "CruxConsumerBoundary.cmake"
                guard.write_text(weakened)
                for name, body in SCENARIOS.items():
                    with self.subTest(weakening=weakening, scenario=name):
                        result, output = self.configure(body, guard)
                        self.assertEqual(result.returncode, 0, output)

    def test_the_definition_does_not_link_the_provider(self):
        text = _FUNCTION.group(0)
        self.assertNotRegex(text, r"\bcrux_service_priority\b(?!_)")
        self.assertNotIn("zephyr_interface", text)
        self.assertNotIn("crux_service_priority_placement", text)


class PublicHeader(unittest.TestCase):
    def test_the_header_names_no_zephyr_type_and_is_marked_experimental(self):
        text = HEADER.read_text()
        includes = re.findall(r'^\s*#\s*include\s*[<"]([^>"\n]+)[>"]', text, re.M)
        self.assertEqual(includes, ["crux/status.h"])
        self.assertIn("Status: Experimental", text)
        self.assertNotRegex(re.sub(r"/\*.*?\*/", "", text, flags=re.S), r"\bk_\w+|struct device|zephyr/")

    def test_the_identifiers_match_the_placement_map(self):
        # An update runs on its caller's thread: it reports progress and has no priority setting.
        names = re.findall(r"^\s*(CRUX_SERVICE_THREAD_\w+)\b", HEADER.read_text(), re.M)
        placement = (COMPONENT / "ports/zephyr/service_priority_zephyr.c").read_text()
        mapped = re.findall(r"\[(CRUX_SERVICE_THREAD_\w+)\]\s*=", placement)
        self.assertEqual(names, mapped + ["CRUX_SERVICE_THREAD_UPDATE", "CRUX_SERVICE_THREAD_SSH",
                                           "CRUX_SERVICE_THREAD_COUNT"])


# The targets and the function that Zephyr and Base supply to the component.
SELECTION = f"""cmake_minimum_required(VERSION 3.28)
project(selection LANGUAGES C)
foreach(name IN ITEMS crux_base zephyr_interface)
    add_library(${{name}} INTERFACE)
endforeach()
add_library(crux::base ALIAS crux_base)
function(zephyr_append_cmake_library)
endfunction()
@SYMBOLS@
add_subdirectory("{COMPONENT}" service_priority)
if(TARGET crux_service_priority)
    get_target_property(sources crux_service_priority SOURCES)
    message(STATUS "provider: ${{sources}}")
endif()
if(TARGET crux::service_priority_zephyr)
    message(STATUS "composition target")
endif()
"""


@unittest.skipUnless(CMAKE, "cmake is not installed")
class Selection(unittest.TestCase):
    def configure(self, *symbols):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "CMakeLists.txt").write_text(SELECTION.replace(
                "@SYMBOLS@", "\n".join(f"set(CONFIG_{name} y)" for name in symbols)))
            result = subprocess.run([CMAKE, "-S", str(root), "-B", str(root / "build")],
                                    capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def test_without_threads_and_update_agent_nothing_is_built(self):
        output = self.configure()
        self.assertNotIn("provider:", output)
        self.assertNotIn("composition target", output)

    def test_threads_bring_the_placement_and_the_progress_reports(self):
        for symbols in (("CRUX_THREAD",), ("CRUX_THREAD", "CRUX_UPDATE_AGENT")):
            with self.subTest(symbols=symbols):
                output = self.configure(*symbols)
                self.assertRegex(output, r"provider: .*service_progress\.c")
                self.assertRegex(output, r"provider: .*service_priority_zephyr\.c")
                self.assertIn("composition target", output)

    def test_the_update_agent_alone_brings_only_the_progress_reports(self):
        # The placement needs the priorities that CRUX_THREAD's Kconfig defines.
        output = self.configure("CRUX_UPDATE_AGENT")
        self.assertRegex(output, r"provider: .*service_progress\.c")
        self.assertNotIn("service_priority_zephyr.c", output)
        self.assertIn("composition target", output)


if __name__ == "__main__":
    unittest.main()
