# SPDX-License-Identifier: Apache-2.0
"""CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE: MCUboot reads the update agent's stored minimum
(docs/update-agent-contract.md, "MCUboot's own check").

The real zephyr/boot/counter/CMakeLists.txt runs over stand-ins for Zephyr's functions. The tests read
which sources it builds and which configurations it refuses. No Zephyr build runs here.
UpdateAgent.boot_counter tests the functions themselves.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
COUNTER = ROOT / "zephyr/boot/counter"
CMAKE = shutil.which("cmake")
OPTION = "CRUX_BOOT_COUNTER_FROM_AGENT_STORE"
CHECK = "MCUBOOT_HW_DOWNGRADE_PREVENTION"
SUITABLE = {CHECK: "y", "UPDATEABLE_IMAGE_NUMBER": 1, "BOOT_VALIDATE_SLOT0": "y",
            "MCUBOOT_USE_TLV_ALLOW_LIST": "y"}

PROJECT = f"""cmake_minimum_required(VERSION 3.28)
project(boot_counter LANGUAGES NONE)
foreach(name IN ITEMS library_named library_include_directories library_link_libraries
        library_compile_options)
    function(zephyr_${{name}})
    endfunction()
endforeach()
function(zephyr_library_sources)
    message(STATUS "sources: ${{ARGN}}")
endfunction()
@CONFIG@
add_subdirectory("{COUNTER}" counter)
"""


@unittest.skipUnless(CMAKE, "cmake is not installed")
class Configuration(unittest.TestCase):
    def configure(self, **symbols):
        config = "\n".join(f"set(CONFIG_{name} {value})" for name, value in symbols.items())
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "CMakeLists.txt").write_text(PROJECT.replace("@CONFIG@", config))
            return subprocess.run([CMAKE, "-S", folder, "-B", f"{folder}/build"],
                                  capture_output=True, text=True)

    def assertRefused(self, reason, **changes):
        """SUITABLE with these changes stops the configuration; None leaves a symbol unset."""
        symbols = {name: value for name, value in {**SUITABLE, **changes}.items() if value is not None}
        result = self.configure(**symbols)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn(reason, re.sub(r"\s+", " ", result.stderr))

    def test_it_builds_the_functions_over_the_agents_own_store_code(self):
        result = self.configure(**SUITABLE)
        self.assertEqual(result.returncode, 0, result.stderr)
        sources = re.search(r"sources: (.*)", result.stdout).group(1).split(";")
        for source in sources:
            self.assertTrue((COUNTER / source).is_file(), source)
        self.assertEqual({Path(source).name for source in sources},
                         {"security_counter_agent_store.c", "update_agent_counter_flash.c",
                          "update_agent_counter_store.c", "update_agent_record_codec.c"})

    def test_it_is_refused_without_mcuboots_check(self):
        self.assertRefused(f"needs CONFIG_{CHECK}=y", **{CHECK: None})

    def test_it_is_refused_with_mcuboots_counter_lock(self):
        self.assertRefused(f"excludes CONFIG_{CHECK}_LOCK", **{f"{CHECK}_LOCK": "y"})

    def test_it_is_refused_with_more_than_one_image(self):
        self.assertRefused("CONFIG_UPDATEABLE_IMAGE_NUMBER=1", UPDATEABLE_IMAGE_NUMBER=2)

    def test_it_is_refused_when_mcuboot_does_not_check_slot_0_at_every_start(self):
        self.assertRefused("needs CONFIG_BOOT_VALIDATE_SLOT0=y", BOOT_VALIDATE_SLOT0=None)
        self.assertRefused("needs CONFIG_BOOT_VALIDATE_SLOT0=y", BOOT_VALIDATE_SLOT0=None,
                           BOOT_VALIDATE_SLOT0_ONCE="y")

    def test_it_is_refused_when_mcuboot_accepts_an_unsigned_counter_entry(self):
        self.assertRefused("needs CONFIG_MCUBOOT_USE_TLV_ALLOW_LIST=y", MCUBOOT_USE_TLV_ALLOW_LIST=None)


class Option(unittest.TestCase):
    def test_the_option_is_experimental_and_off_by_default(self):
        kconfig = (COUNTER / "Kconfig").read_text()
        entry = re.search(rf"^config {OPTION}\n((?:[ \t]+.*\n|\n)+)", kconfig, re.M).group(1)
        self.assertRegex(entry, r'\tbool "[^"]+\[EXPERIMENTAL\]"\n')
        self.assertNotIn("default", entry.split("\thelp\n")[0])
        self.assertIn('rsource "boot/counter/Kconfig"', (ROOT / "zephyr/Kconfig").read_text())

    def test_nothing_in_the_repository_selects_or_sets_it(self):
        """Off in every composition: turning it on is the product's decision."""
        for path in [*ROOT.glob("zephyr/**/Kconfig*"), *ROOT.glob("framework/**/Kconfig*"),
                     *ROOT.glob("zephyr/**/*.conf"), *ROOT.glob("samples/**/*.conf"),
                     *ROOT.glob("templates/**/*.conf")]:
            self.assertNotRegex(path.read_text(), rf"(select|imply) {OPTION}|CONFIG_{OPTION}=y", str(path))

    def test_the_module_builds_it_only_under_the_option(self):
        module = (ROOT / "zephyr/CMakeLists.txt").read_text()
        guarded = re.search(rf"if\(CONFIG_{OPTION}\)\n    add_subdirectory\([^)]*/boot/counter\"", module)
        self.assertIsNotNone(guarded, "add_subdirectory() of boot/counter under the option")
        self.assertEqual(module.count("/boot/counter"), 1)


if __name__ == "__main__":
    unittest.main()
