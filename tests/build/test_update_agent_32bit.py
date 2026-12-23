# SPDX-License-Identifier: Apache-2.0
"""The update agent compiles without a warning for a target with a 32-bit size_t.

The Host suites build for 64 bits, where size_t can hold more than UINT32_MAX. On a board it cannot,
and GCC then reports a comparison that is always false (-Wtype-limits, part of -Wextra), which
-Werror turns into a build error. These cases compile the component's portable sources with the
component's own warning flags. They need GCC, because Clang does not report such a comparison. The
C library is not needed: GCC brings the freestanding headers, and the folder below declares the few
functions that the sources use, so gcc -m32 works without the multilib packages.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
COMPONENT = REPO / "components/update_agent"
FLAGS = ["-std=c11", "-ffreestanding", "-fsyntax-only", "-Wall", "-Wextra", "-Wpedantic",
         "-Wtype-limits", "-Werror"]
COMPILERS = (["gcc", "-m32"], ["arm-zephyr-eabi-gcc"], ["arm-none-eabi-gcc"])
NO_COMPILER = ("no GCC for a 32-bit target: needs gcc with -m32 (x86-64), arm-zephyr-eabi-gcc or "
               "arm-none-eabi-gcc on the PATH")
LIBC = {
    "string.h": """#include <stddef.h>
void *memcpy(void *to, const void *from, size_t size);
void *memmove(void *to, const void *from, size_t size);
void *memset(void *to, int value, size_t size);
int memcmp(const void *left, const void *right, size_t size);
int strcmp(const char *left, const char *right);
size_t strlen(const char *text);
""",
    "stdio.h": """#include <stddef.h>
int snprintf(char *to, size_t size, const char *format, ...);
""",
}
# The private roots that the management port's build gives the commands' progress port: the agent's own
# ports, and the service threads' header from the target crux_service_priority_placement.
PROGRESS_PORT_ROOTS = (COMPONENT / "src", REPO / "components/service_priority/src",
                       REPO / "components/service_priority/ports/zephyr/include")
COUNTER = "-DCRUX_UPDATE_AGENT_COUNTER=1"
PROVISIONED = "-DCRUX_UPDATE_AGENT_COUNTER_PROVISIONED=1"
SERVICE = "-DCRUX_UPDATE_AGENT_SERVICE=1"
# With and without the service functions; the manufacturing option needs them.
CONFIGURATIONS = ([], [COUNTER], [COUNTER, SERVICE], [COUNTER, PROVISIONED],
                  [COUNTER, PROVISIONED, SERVICE],
                  [COUNTER, PROVISIONED, SERVICE, "-DCRUX_UPDATE_AGENT_COUNTER_MANUFACTURING=1"])
PROBE = """#include <stddef.h>
#ifdef __clang__
#error "Clang under the name gcc, as on macOS"
#endif
_Static_assert(sizeof(size_t) == 4, "32-bit size_t");
"""
ALWAYS_FALSE = """#include <stddef.h>
#include <stdint.h>
int too_large(size_t size);
int too_large(size_t size) { return (uint64_t)size > UINT32_MAX; }
"""


def run(compiler, *arguments):
    return subprocess.run([*compiler, *FLAGS, *map(str, arguments)], capture_output=True,
                          text=True, check=False)


class Compile32BitTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.dir = Path(folder.name)
        probe = cls.write("probe.c", PROBE)
        cls.compiler = next((c for c in COMPILERS
                             if shutil.which(c[0]) and run(c, probe).returncode == 0), None)
        if cls.compiler is None:
            raise unittest.SkipTest(NO_COMPILER)
        (cls.dir / "libc").mkdir()
        for name, text in LIBC.items():
            cls.write(f"libc/{name}", text)

    @classmethod
    def write(cls, name, text):
        path = cls.dir / name
        path.write_text(text)
        return path

    def test_the_compiler_reports_a_comparison_that_is_always_false(self):
        result = run(self.compiler, self.write("always_false.c", ALWAYS_FALSE))
        self.assertNotEqual(0, result.returncode)
        self.assertIn("type-limits", result.stderr)

    def assert_compiles(self, folder, configurations):
        sources = sorted((COMPONENT / folder).glob("*.c"))
        self.assertTrue(sources, f"no source in {folder}")
        includes = [f"-I{path}" for path in sorted((REPO / "components").glob("*/include"))]
        includes += [f"-I{COMPONENT / 'management/include'}", f"-I{COMPONENT / folder}",
                     *(f"-I{path}" for path in PROGRESS_PORT_ROOTS),
                     "-isystem", self.dir / "libc"]
        for source in sources:
            for defines in configurations:
                with self.subTest(source=source.name, defines=defines):
                    result = run(self.compiler, *includes, *defines, source)
                    self.assertEqual(0, result.returncode, result.stderr)

    def test_the_core_compiles_in_every_counter_configuration(self):
        self.assert_compiles("src", CONFIGURATIONS)

    def test_the_management_commands_compile(self):
        self.assert_compiles("management/src", ([],))


if __name__ == "__main__":
    unittest.main()
