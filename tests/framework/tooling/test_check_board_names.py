# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/check_board_names.py, the board-name check of criterion 30 (requirement PORT1).

The rules held here:

- the check reads every C source and header of the framework module (framework/ and zephyr/), of the
  application interface (include/) and of the base image: the sources that applications/managed_controller/CMakeLists.txt adds
  outside every block or directly in the branch of if(CONFIG_CRUX_FRAMEWORK), with the
  local headers that they include outside every preprocessor conditional;
- it reads nothing else: the application template, the tests, the configurations built on the
  workload, board files, Kconfig and CMake files stay outside, as the criterion says (gap C12, D9);
- a board or SoC name in one of those files fails the check with the file and the line, in code and
  in comments alike, with an underscore or a hyphen as separator; the name of the simulation target
  native_sim does not;
- the sources of this repository pass, and the CI map runs the check in the Boundary job.
"""

import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "scripts" / "framework" / "check_board_names.py"
sys.path.insert(0, str(ROOT / "scripts" / "framework"))
sys.path.insert(0, str(ROOT / "tests" / "framework" / "tooling"))

import check_board_names  # noqa: E402
import ci_map  # noqa: E402

APP_CMAKE = """\
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(p)
target_sources(app PRIVATE src/main.c src/composition.c)
if(CONFIG_X)
    target_sources(app PRIVATE src/extra.c)
endif()
"""
MAIN = """\
/* SPDX-License-Identifier: Apache-2.0 */
#ifdef CONFIG_X
#include "extra.h"
#endif
#include "composition.h"
int main(void) { return 0; }
"""
GUARDED_HEADER = """\
#ifndef COMPOSITION_H
#define COMPOSITION_H
#include "inner.h"
#ifdef CONFIG_Y
#include "conditional.h"
#endif
#endif
"""


class Tree:
    """A throwaway repository tree with files written from a dict."""

    def __init__(self, files):
        self._dir = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self._dir.name).resolve()
        base = {"applications/managed_controller/CMakeLists.txt": APP_CMAKE, "applications/managed_controller/src/main.c": MAIN,
                "applications/managed_controller/src/composition.c": '#include "composition.h"\n',
                "applications/managed_controller/src/composition.h": "int c(void);\n"}
        base.update(files)
        for name, text in base.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)

    def __enter__(self):
        return self.root

    def __exit__(self, *exc):
        self._dir.cleanup()


def relative(root, paths):
    return sorted(p.relative_to(root.resolve()).as_posix() for p in paths)


class Names(unittest.TestCase):
    def assert_names(self, text):
        self.assertTrue(check_board_names.names_in(text), text)

    def assert_clean(self, text):
        self.assertEqual([], check_board_names.names_in(text), text)

    def test_the_reference_board_and_soc_in_every_spelling(self):
        for text in ("mimxrt1060_evk@B//qspi", "MIMXRT1062", "the RT1060-EVKB", "i.MX RT1060",
                     "imxrt_wdog", "CONFIG_SOC_MIMXRT1062_CM7", "CONFIG_BOARD_MIMXRT1060_EVK",
                     "an nxp,imx-wdog node", "EVKB", "RT106x", "rt1062"):
            with self.subTest(text=text):
                self.assert_names(text)

    def test_other_board_and_soc_families(self):
        for text in ("stm32f4", "STM32H7", "nucleo_f401re", "nrf52840dk", "NRF5340", "esp32s3",
                     "qemu_x86", "qemu_cortex_m3", "frdm_k64f", "rp2040", "lpc55s69", "lpcxpresso55s69",
                     "efr32mg24", "samd21", "atsame54", "RT1170", "mimxrt1170_evk", "s32k3",
                     "mcxn947", "arduino_uno_r4", "beagleplay", "rpi_pico", "mimxrt1060-evk",
                     "frdm-k64f", "nucleo-f401re", "qemu-x86", "rpi-pico", "nrf52840-dk", "esp32-s3"):
            with self.subTest(text=text):
                self.assert_names(text)

    def test_generic_words_and_the_simulation_target_are_not_names(self):
        for text in ("the board overlay", "the SoC", "a socket", "requirement PORT1", "Cortex-M",
                     "native_sim", "native_sim/native/64", "CONFIG_BOARD_NATIVE_SIM",
                     "importance of the maximum", "start", "struct crux_retained", "x86 hosts",
                     "samples", "evaluation", "the reset cause SOFTWARE", "rt_thread"):
            with self.subTest(text=text):
                self.assert_clean(text)

    def test_a_name_is_reported_with_its_text(self):
        found = check_board_names.names_in("Crux System on the RT1060-EVKB board")
        self.assertIn("RT1060", " ".join(found))


class Scope(unittest.TestCase):
    def test_framework_module_interface_and_base_image_sources_are_read(self):
        files = {"framework/src/a.c": "", "framework/ports/zephyr/b.h": "", "framework/compose/c.c": "",
                 "zephyr/d.c": "", "framework/include/crux/fwk/framework.h": "",
                 "applications/managed_controller/src/main.c": MAIN, "applications/managed_controller/src/composition.h": GUARDED_HEADER,
                 "applications/managed_controller/src/inner.h": "", "applications/managed_controller/src/conditional.h": "", "applications/managed_controller/src/extra.h": "",
                 "applications/managed_controller/src/extra.c": ""}
        with Tree(files) as root:
            self.assertEqual(
                ["applications/managed_controller/src/composition.c", "applications/managed_controller/src/composition.h", "applications/managed_controller/src/inner.h", "applications/managed_controller/src/main.c",
                 "framework/compose/c.c", "framework/include/crux/fwk/framework.h",
                 "framework/ports/zephyr/b.h", "framework/src/a.c"],
                relative(root, check_board_names.scope(root)))

    def test_the_template_tests_board_files_and_build_files_are_outside(self):
        files = {"templates/framework-product/app/src/main.c": "", "tests/framework/fixture/src/app.c": "",
                 "applications/managed_controller/boards/b.overlay": "", "applications/managed_controller/conf/base.conf": "", "framework/Kconfig": "",
                 "framework/CMakeLists.txt": "", "applications/managed_controller/src/health_policy.h": "", "applications/managed_controller/os/x.c": "",
                 "framework/management/site/page.js": "", "workload/src/cycle.c": ""}
        with Tree(files) as root:
            names = relative(root, check_board_names.scope(root))
            for outside in files:
                self.assertNotIn(outside, names)

    def test_only_the_top_level_sources_of_the_application_are_the_base_image(self):
        with Tree({}) as root:
            self.assertEqual(["applications/managed_controller/src/composition.c", "applications/managed_controller/src/main.c"],
                             relative(root, check_board_names.top_level_app_sources(root)))

    def test_nested_blocks_of_the_application_build_file_are_skipped(self):
        cmake = ("if(A)\n  foreach(x IN LISTS y)\n    target_sources(app PRIVATE src/x.c)\n  endforeach()\n"
                 "endif()\nfunction(f)\n  target_sources(app PRIVATE src/f.c)\nendfunction()\n"
                 "target_sources(app PRIVATE\n    src/main.c # comment\n)\n")
        with Tree({"applications/managed_controller/CMakeLists.txt": cmake, "applications/managed_controller/src/x.c": "", "applications/managed_controller/src/f.c": ""}) as root:
            self.assertEqual(["applications/managed_controller/src/main.c"], relative(root, check_board_names.top_level_app_sources(root)))

    def test_sources_of_the_framework_block_are_the_base_image(self):
        cmake = ("target_sources(app PRIVATE src/main.c)\n"
                 "if(CONFIG_CRUX_FRAMEWORK)\n"
                 "    target_sources(app PRIVATE src/framework_glue.c)\n"
                 "    if(CONFIG_OTHER)\n        target_sources(app PRIVATE src/nested.c)\n    endif()\n"
                 "else()\n    target_sources(app PRIVATE src/without_framework.c)\nendif()\n"
                 "if(CONFIG_CRUX_CONTROLLER_WORKLOAD)\n    target_sources(app PRIVATE src/workload.c)\nendif()\n")
        files = {"applications/managed_controller/CMakeLists.txt": cmake, "applications/managed_controller/src/framework_glue.c": "", "applications/managed_controller/src/nested.c": "",
                 "applications/managed_controller/src/without_framework.c": "", "applications/managed_controller/src/workload.c": ""}
        with Tree(files) as root:
            self.assertEqual(["applications/managed_controller/src/framework_glue.c", "applications/managed_controller/src/main.c"],
                             relative(root, check_board_names.top_level_app_sources(root)))

    def test_no_top_level_source_is_a_problem(self):
        with Tree({"applications/managed_controller/CMakeLists.txt": "if(A)\ntarget_sources(app PRIVATE src/main.c)\nendif()\n"}) as root:
            problems = check_board_names.problems(root)
            self.assertTrue(any("no base image source" in p for p in problems), problems)


class Problems(unittest.TestCase):
    def test_a_name_in_each_kind_of_file_fails_with_its_line(self):
        cases = {
            "framework/ports/zephyr/w.c": "/* x */\n/* Crux System on the RT1060-EVKB */\n",
            "framework/src/p.h": "#define LIMIT 1 /* mimxrt1062 */\n",
            "framework/include/crux/fwk/framework.h": "/* stm32 */\n",
            "framework/compose/m.c": "#if defined(CONFIG_SOC_MIMXRT1062_CM7)\n#endif\n",
            "applications/managed_controller/src/main.c": MAIN + "/* i.MX RT1060 */\n",
            "applications/managed_controller/src/composition.h": "/* esp32 */\n",
        }
        for name, text in cases.items():
            with self.subTest(name=name), Tree({name: text}) as root:
                problems = check_board_names.problems(root)
                self.assertEqual(1, len(problems), problems)
                self.assertTrue(problems[0].startswith(f"{name}:"), problems)

    def test_a_name_outside_the_scope_passes(self):
        files = {"templates/framework-product/app/src/main.c": "/* RT1060 */\n", "applications/managed_controller/src/health_policy.h": "/* RT1060 */\n",
                 "applications/managed_controller/src/conditional.h": "/* RT1060 */\n", "applications/managed_controller/src/composition.h": GUARDED_HEADER,
                 "applications/managed_controller/src/inner.h": "", "applications/managed_controller/boards/mimxrt1060_evk.conf": "# RT1060\n",
                 "framework/Kconfig": "depends on SOC_MIMXRT1062\n", "tests/framework/x.c": "/* RT1060 */\n"}
        with Tree(files) as root:
            self.assertEqual([], check_board_names.problems(root))

    def test_native_sim_passes(self):
        with Tree({"framework/src/f.c": "/* Built only for native_sim (native_sim/native/64). */\n"}) as root:
            self.assertEqual([], check_board_names.problems(root))

    def test_the_command_fails_with_status_1_and_passes_with_0(self):
        with Tree({"framework/src/f.c": "/* nrf52840 */\n"}) as root:
            bad = subprocess.run([sys.executable, str(SCRIPT), "--repo", str(root)],
                                 capture_output=True, text=True)
        self.assertEqual(1, bad.returncode, bad.stdout + bad.stderr)
        self.assertIn("framework/src/f.c:1:", bad.stderr)
        with Tree({"framework/src/f.c": "/* the board */\n"}) as root:
            good = subprocess.run([sys.executable, str(SCRIPT), "--repo", str(root)],
                                  capture_output=True, text=True)
        self.assertEqual(0, good.returncode, good.stdout + good.stderr)


class ThisRepository(unittest.TestCase):
    def test_the_sources_of_this_repository_name_no_board(self):
        self.assertEqual([], check_board_names.problems(ROOT))

    def test_the_scope_holds_the_known_files(self):
        names = relative(ROOT, check_board_names.scope(ROOT))
        for name in ("applications/managed_controller/src/main.c", "applications/managed_controller/src/composition.c", "applications/managed_controller/src/composition.h",
                     "framework/include/crux/fwk/framework.h", "framework/src/framework.c",
                     "framework/ports/zephyr/supervisor_zephyr.c", "framework/compose/management_start.c"):
            self.assertIn(name, names)
        for name in ("applications/managed_controller/src/health_policy.h", "applications/managed_controller/src/health.c", "templates/framework-product/app/src/main.c"):
            self.assertNotIn(name, names)



@ci_map.needs_tomllib
class CiMap(unittest.TestCase):
    def test_the_boundary_job_runs_the_check(self):
        self.assertIn("board-name-check", ci_map.ids("boundary"))
        check = ci_map.check("board-name-check")
        self.assertEqual("python scripts/framework/check_board_names.py\n", check["run"])
        self.assertEqual("always", check["scope"])


if __name__ == "__main__":
    unittest.main()
