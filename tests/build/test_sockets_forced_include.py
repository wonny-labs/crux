"""Build a consumer of the Zephyr crux::sockets usage target with the Host compiler.

The Zephyr usage target force-includes a declaration-only header (docs/networking-contract.md).
This check compiles a C, a C++ and an assembly source of a consumer target with the real usage
requirements, modelled without a Zephyr SDK. The Zephyr fixture tests/networking_zephyr repeats
the C and assembly cases, and tests/networking_consumer/cpp_probe.cpp the C++ case, with the
pinned toolchain.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
CMAKE = shutil.which("cmake")

SOURCES = {
    # Issue #636: the forced C declaration must not reach the assembler.
    "probe.S": ".text\n.globl crux_sockets_assembly_probe\ncrux_sockets_assembly_probe:\n",
    # Issue #634: gethostname() and close() are declared without any include.
    "probe.c": ("int crux_sockets_c_probe(char *name, int descriptor)\n"
                "{\n    return gethostname(name, 8) + close(descriptor);\n}\n"),
    "probe.cpp": ('extern "C" int crux_sockets_cpp_probe(char *name, int descriptor)\n'
                  "{\n    return gethostname(name, 8) + close(descriptor);\n}\n"),
}


@unittest.skipUnless(CMAKE, "CMake is required")
class SocketsForcedIncludeTest(unittest.TestCase):
    def build(self, source):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / source).write_text(SOURCES[source])
            (root / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.28)\nproject(probe LANGUAGES C CXX ASM)\n"
                f'include("{REPO}/cmake/CruxConsumerBoundary.cmake")\n'
                f'include("{REPO}/tests/consumer_boundary/mock_zephyr.cmake")\n'
                "set(CONFIG_CRUX_SOCKETS ON)\n"
                "add_custom_target(zephyr_generated_headers)\n"
                f'add_subdirectory("{REPO}/zephyr" zephyr-module)\n'
                f"add_library(consumer OBJECT {source})\n"
                "target_link_libraries(consumer PRIVATE crux::sockets)\n"
                "set_target_properties(consumer PROPERTIES C_STANDARD 17 C_EXTENSIONS OFF\n"
                "    CXX_STANDARD 17 CXX_EXTENSIONS OFF)\n"
                "target_compile_options(consumer PRIVATE\n"
                '    "$<$<COMPILE_LANGUAGE:C,CXX>:-Wall;-Wextra;-Werror>"\n'
                '    "$<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration>")\n')
            configured = subprocess.run([CMAKE, "-S", str(root), "-B", str(root / "build")],
                                        capture_output=True, text=True)
            if configured.returncode != 0:
                return configured
            return subprocess.run([CMAKE, "--build", str(root / "build"), "--target", "consumer",
                                   "--verbose"],
                                  capture_output=True, text=True)

    def test_assembly_source_of_a_consumer_builds(self):
        result = self.build("probe.S")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_c_consumer_gets_the_declarations(self):
        result = self.build("probe.c")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_cpp_consumer_gets_the_declarations(self):
        result = self.build("probe.cpp")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
