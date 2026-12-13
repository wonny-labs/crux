# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-core-framework-boundary.py, boundary check B-3 of ADR-0032.

A file under components/ fails when it includes a framework header, uses a framework name or links
the framework target. Only the standard library is used.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-core-framework-boundary.py"


def check(root):
    return subprocess.run([sys.executable, str(SCRIPT), "--root", str(root)], capture_output=True, text=True,
                          check=False)


class CoreFrameworkBoundaryTest(unittest.TestCase):
    def tree(self, files):
        """Make a tree with the framework headers of this repository and the given files."""
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        for header in ("framework/include/crux/app.h", "framework/include/crux/framework.h",
                       "framework/test/include/crux/framework_test.h"):
            (root / header).parent.mkdir(parents=True, exist_ok=True)
            (root / header).write_text("/* header */\n")
        for name, text in files.items():
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        return root

    def assert_fails(self, files, expected):
        result = check(self.tree(files))
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn(expected, result.stdout + result.stderr)

    def test_core_without_framework_passes(self):
        result = check(self.tree({
            "components/gpio/src/gpio.c": "#include <crux/gpio.h>\n/* an application calls the framework */\n",
            "components/gpio/CMakeLists.txt": "target_link_libraries(crux_gpio PRIVATE crux::base)\n",
            "components/gpio/Kconfig": "config CRUX_GPIO\n\tbool \"GPIO\"\n",
        }))
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_a_framework_header_fails(self):
        self.assert_fails({"components/gpio/src/gpio.c": "#include <crux/app.h>\n"},
                          "components/gpio/src/gpio.c:1: includes the framework header crux/app.h")
        self.assert_fails({"components/gpio/src/gpio.c": '#include "crux/framework_test.h"\n'},
                          "crux/framework_test.h")

    def test_a_framework_name_fails(self):
        self.assert_fails({"components/web/src/web.c": "int x;\nvoid f(void) { crux_framework_start(); }\n"},
                          "components/web/src/web.c:2: uses the framework name crux_framework_start")
        self.assert_fails({"components/web/src/web.c": "crux_app_context_t *context;\n"}, "crux_app_context_t")
        self.assert_fails({"components/web/Kconfig": "config X\n\tdepends on CRUX_FRAMEWORK_MANAGEMENT\n"},
                          "CRUX_FRAMEWORK_MANAGEMENT")
        self.assert_fails({"components/web/src/web.c": "#if CONFIG_CRUX_FRAMEWORK\n#endif\n"},
                          "CONFIG_CRUX_FRAMEWORK")

    def test_the_framework_target_fails(self):
        self.assert_fails({"components/web/CMakeLists.txt": "target_link_libraries(crux_web PRIVATE crux::framework)\n"},
                          "components/web/CMakeLists.txt:1: links the framework target crux::framework")

    def test_a_missing_framework_tree_is_an_error(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        (Path(folder.name) / "components").mkdir()
        self.assertEqual(2, check(folder.name).returncode)

    def test_this_repository_passes(self):
        result = check(REPO)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
