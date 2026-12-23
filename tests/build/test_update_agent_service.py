# SPDX-License-Identifier: Apache-2.0
"""The service interface of the update agent: <crux/update_agent_service.h>, the usage target
crux::update_agent_service and the option CRUX_UPDATE_AGENT_SERVICE (docs/update-agent-contract.md,
"Service functions").

Host: a small project adds the real component definitions, so the tests see the real targets. The
option builds the three service functions into the core and defines the target. Without it, the library
has none of their symbols and the target does not exist. A C and a C++ program link and call all three
functions through the target. A consumer that links only crux::update_agent cannot include the header. Wrong combinations of options do not configure.

Zephyr: the real refusals of zephyr/CMakeLists.txt run with `cmake -P`, and the real port definition is
configured over stand-ins for the targets that Zephyr supplies. No Zephyr build runs here.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
COMPONENT = ROOT / "components/update_agent"
TESTS = ROOT / "tests/update_agent"
PRIVATE_HEADER = COMPONENT / "src/update_agent_port.h"
SERVICE_HEADER = COMPONENT / "include/crux/update_agent_service.h"
KCONFIG = (ROOT / "zephyr/Kconfig").read_text()
MODULE_CMAKE = (ROOT / "zephyr/CMakeLists.txt").read_text()
CMAKE = shutil.which("cmake")
NM = shutil.which("nm")

FUNCTIONS = {"crux_update_counter_provision", "crux_update_counter_recovery_check",
             "crux_update_counter_recovery_finish"}
COUNTER = "CRUX_UPDATE_AGENT_COUNTER"
PROVISIONED = "CRUX_UPDATE_AGENT_COUNTER_PROVISIONED"
MANUFACTURING = "CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING"
SERVICE = "CRUX_UPDATE_AGENT_SERVICE"

PROJECT = f"""cmake_minimum_required(VERSION 3.28)
project(update_agent_service_consumer LANGUAGES C CXX)
set(CRUX_BUILD_TESTS ON) # the Host double of the image state port
add_subdirectory("{ROOT}/components/image_state" image_state)
add_subdirectory("{COMPONENT}" update_agent)
include("{ROOT}/cmake/CruxConsumerBoundary.cmake")
"""
# Two programs. The fakes supply the agent's ports as objects and link no Crux library, so only the
# usage target can bring the agent into the link.
CONSUMERS = f"""
add_library(port_fakes OBJECT "{TESTS}/medium.c" "{TESTS}/harness.c")
target_include_directories(port_fakes PRIVATE "{COMPONENT}/include" "{COMPONENT}/src"
    "{ROOT}/components/image_state/include" "{ROOT}/components/image_state/src"
    "{ROOT}/components/image_state/ports/host")
add_executable(consumer_c "{TESTS}/service_consumer.c")
add_executable(consumer_cpp "{TESTS}/service_consumer.cpp")
set_target_properties(consumer_cpp PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
foreach(consumer IN ITEMS consumer_c consumer_cpp)
    target_sources(${{consumer}} PRIVATE $<TARGET_OBJECTS:port_fakes> $<TARGET_OBJECTS:crux_image_state_host>)
    target_link_libraries(${{consumer}} PRIVATE @TARGET@)
    target_compile_options(${{consumer}} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    crux_assert_portable_consumer(${{consumer}})
endforeach()
"""

# The targets and the function that Zephyr and the image state port supply to the port definition.
ZEPHYR_STAND_INS = f"""cmake_minimum_required(VERSION 3.28)
project(update_agent_port LANGUAGES C)
foreach(name IN ITEMS crux_image_state_api crux_image_state_zephyr zephyr_interface MCUBOOT_BOOTUTIL
        crux_service_priority_placement)
    add_library(${{name}} INTERFACE)
endforeach()
add_library(crux::image_state ALIAS crux_image_state_api)
function(zephyr_append_cmake_library)
endfunction()
set(CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS y)
add_subdirectory("{COMPONENT}/ports/zephyr" update_agent)
get_target_property(definitions crux_update_agent_zephyr COMPILE_DEFINITIONS)
message(STATUS "core definitions: ${{definitions}}")
if(TARGET crux::update_agent_service)
    get_target_property(usage crux_update_agent_service INTERFACE_COMPILE_DEFINITIONS)
    get_target_property(links crux_update_agent_service INTERFACE_LINK_LIBRARIES)
    message(STATUS "service target: ${{usage}} over ${{links}}")
endif()
get_target_property(agent crux_update_agent INTERFACE_COMPILE_DEFINITIONS)
get_target_property(api crux_update_agent_api INTERFACE_COMPILE_DEFINITIONS)
message(STATUS "agent target: ${{agent}} ${{api}}")
"""


def code(text):
    """C text without its comments."""
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def flat(result):
    """The whole output on one line: CMake wraps its messages."""
    return " ".join((result.stdout + result.stderr).split())


@unittest.skipUnless(CMAKE, "cmake is not installed")
class CMakeCase(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.source = Path(folder.name)
        self.build = self.source / "build"

    def configure(self, text, options=()):
        (self.source / "CMakeLists.txt").write_text(text)
        return subprocess.run([CMAKE, "-S", str(self.source), "-B", str(self.build),
                               *[f"-D{name}=ON" for name in options]], capture_output=True, text=True)

    def make(self, target):
        return subprocess.run([CMAKE, "--build", str(self.build), "--target", target],
                              capture_output=True, text=True)


class HostBuild(CMakeCase):
    def core_symbols(self, options):
        """The service functions that the core library defines, as nm reads them."""
        result = self.configure(PROJECT, options)
        self.assertEqual(result.returncode, 0, result.stderr)
        result = self.make("crux_update_agent_core")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        library = next(self.build.rglob("libcrux_update_agent_core.a"))
        listing = subprocess.run([NM, "-g", str(library)], capture_output=True, text=True, check=True)
        symbols = {match.group(1) for match in
                   re.finditer(r"^\S+ T _?(crux_\w+)$", listing.stdout, re.M)}
        self.assertIn("crux_update_begin", symbols, "nm shows no function of the agent")
        return {name for name in symbols if re.search(r"provision|recovery", name)}

    @unittest.skipUnless(NM, "nm is not installed")
    def test_without_the_option_the_library_has_no_service_symbol(self):
        for options in ((), (COUNTER,), (COUNTER, PROVISIONED)):
            with self.subTest(options=options):
                self.assertEqual(self.core_symbols(options), set())
                shutil.rmtree(self.build)

    @unittest.skipUnless(NM, "nm is not installed")
    def test_with_the_option_the_library_has_the_three_functions(self):
        for options in ((COUNTER, SERVICE), (COUNTER, PROVISIONED, SERVICE),
                        (COUNTER, PROVISIONED, MANUFACTURING, SERVICE)):
            with self.subTest(options=options):
                self.assertEqual(self.core_symbols(options), FUNCTIONS)
                shutil.rmtree(self.build)

    def test_c_and_cxx_programs_link_and_run_with_only_the_service_target(self):
        result = self.configure(PROJECT + CONSUMERS.replace("@TARGET@", "crux::update_agent_service"),
                                (COUNTER, SERVICE))
        self.assertEqual(result.returncode, 0, result.stderr)
        for target in ("consumer_c", "consumer_cpp"):
            with self.subTest(target=target):
                result = self.make(target)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                result = subprocess.run([str(self.build / target)], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_without_the_option_the_service_target_does_not_exist(self):
        result = self.configure(PROJECT + CONSUMERS.replace("@TARGET@", "crux::update_agent_service"),
                                (COUNTER,))
        self.assertNotEqual(result.returncode, 0)
        self.assertRegex(flat(result), r"crux::update_agent_service.*not found|unknown consumer target")

    def test_a_consumer_of_the_agent_target_cannot_include_the_header(self):
        for options in ((COUNTER,), (COUNTER, SERVICE)):
            result = self.configure(PROJECT + CONSUMERS.replace("@TARGET@", "crux::update_agent"), options)
            self.assertEqual(result.returncode, 0, result.stderr)
            for target in ("consumer_c", "consumer_cpp"):
                with self.subTest(options=options, target=target):
                    result = self.make(target)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("link crux::update_agent_service", flat(result))
            shutil.rmtree(self.build)

    def test_wrong_combinations_do_not_configure(self):
        for options, message in (((SERVICE,), f"{SERVICE} needs {COUNTER}"),
                                 ((COUNTER, PROVISIONED, MANUFACTURING),
                                  f"{MANUFACTURING} needs {SERVICE}")):
            with self.subTest(options=options):
                result = self.configure(PROJECT, options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, flat(result))
                shutil.rmtree(self.build)

    def test_the_core_refuses_wrong_combinations_itself(self):
        # A composition that lists the core sources names the definitions itself.
        for definitions, message in (((SERVICE,), f"{SERVICE} needs {COUNTER}"),
                                     ((COUNTER, PROVISIONED, MANUFACTURING),
                                      f"{MANUFACTURING} needs {SERVICE}")):
            with self.subTest(definitions=definitions):
                result = subprocess.run(
                    ["cc", "-std=c17", "-fsyntax-only", *[f"-D{name}=1" for name in definitions],
                     f"-I{COMPONENT / 'include'}", f"-I{ROOT / 'components/image_state/include'}",
                     str(COMPONENT / "src/update_agent.c")], capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)


class ZephyrBuild(CMakeCase):
    def refusal(self, symbols):
        """Runs the module's real checks of the service option, which stand before the port's directory."""
        start = MODULE_CMAKE.index(f"if(CONFIG_{SERVICE}")
        checks = MODULE_CMAKE[start:MODULE_CMAKE.index("if(CONFIG_CRUX_UPDATE_AGENT)\n")]
        script = self.source / "checks.cmake"
        script.write_text("cmake_minimum_required(VERSION 3.20)\n"
                          + "".join(f"set(CONFIG_{name} y)\n" for name in symbols) + checks)
        return subprocess.run([CMAKE, "-P", str(script)], capture_output=True, text=True)

    def test_the_module_refuses_wrong_combinations(self):
        agent = "CRUX_UPDATE_AGENT"
        for symbols, message in (
                ((SERVICE,), f"CONFIG_{SERVICE} needs CONFIG_{COUNTER}"),
                ((agent, SERVICE), f"CONFIG_{SERVICE} needs CONFIG_{COUNTER}"),
                ((agent, COUNTER, PROVISIONED, MANUFACTURING),
                 f"CONFIG_{MANUFACTURING} needs CONFIG_{SERVICE}")):
            with self.subTest(symbols=symbols):
                result = self.refusal(symbols)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, flat(result))
        for symbols in ((), (agent,), (agent, COUNTER), (agent, COUNTER, PROVISIONED),
                        (agent, COUNTER, SERVICE), (agent, COUNTER, PROVISIONED, SERVICE),
                        (agent, COUNTER, PROVISIONED, MANUFACTURING, SERVICE)):
            with self.subTest(symbols=symbols):
                result = self.refusal(symbols)
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_the_symbol_is_off_by_default_and_reaches_the_refusal(self):
        entry = re.search(rf"^config {SERVICE}\n((?:[ \t]+.*\n|\n)+)", KCONFIG, re.M)
        self.assertIsNotNone(entry, f"no Kconfig symbol {SERVICE}")
        attributes = entry.group(1).split("\thelp\n")[0]
        self.assertRegex(attributes, r"\tbool \"[^\n]*\[EXPERIMENTAL\]\"\n")
        self.assertNotIn("default", attributes)
        # A dependency on the counter check would drop the symbol with a warning only.
        self.assertEqual(re.findall(r"depends on (.*)", attributes), ["CRUX_MODULE"])
        self.assertNotRegex(KCONFIG, rf"(?:select|imply) {SERVICE}\b")

    def port(self, *symbols):
        text = ZEPHYR_STAND_INS.replace(
            "add_subdirectory", "".join(f"set(CONFIG_{name} y)\n" for name in symbols) + "add_subdirectory", 1)
        result = self.configure(text)
        self.assertEqual(result.returncode, 0, result.stderr)
        shutil.rmtree(self.build)
        return result.stdout

    def test_the_port_follows_the_symbol(self):
        output = self.port(COUNTER, SERVICE)
        self.assertRegex(output, rf"core definitions: .*{SERVICE}=1")
        self.assertIn(f"service target: {SERVICE}=1 over crux_update_agent", output)
        self.assertNotIn(SERVICE, re.search(r"agent target: .*", output).group(0))
        output = self.port(COUNTER, PROVISIONED)
        self.assertRegex(output, rf"core definitions: .*{COUNTER}=1")
        self.assertNotIn(SERVICE, output)
        self.assertNotIn("service target", output)


class Headers(unittest.TestCase):
    def test_the_service_header_is_the_only_home_of_the_functions(self):
        header = code(SERVICE_HEADER.read_text())
        for path in [PRIVATE_HEADER, COMPONENT / "include/crux/update_agent.h"]:
            text = code(path.read_text())
            for name in FUNCTIONS:
                with self.subTest(header=path.name, function=name):
                    self.assertNotIn(name, text)
                    self.assertIn(name, header)

    def test_the_service_header_declares_no_port_and_no_test_control(self):
        self.assertNotRegex(code(SERVICE_HEADER.read_text()), r"crux_update_port_|crux_update_core_reset")


if __name__ == "__main__":
    unittest.main()
