# SPDX-License-Identifier: Apache-2.0
"""Checks that the base build job keeps the gate required and publishes no build output.

The base job of framework.yml runs the checks of the job framework-base of scripts/ci/checks.toml (ci_map)."""

import pathlib
import unittest

import yaml

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
WORKFLOWS = ROOT / ".github" / "workflows"
BOARD = "mimxrt1060_evk@B//qspi"


def load_ci():
    return yaml.safe_load((WORKFLOWS / "framework.yml").read_text())


def base_commands():
    jobs = load_ci()["jobs"]
    assert "base" in jobs, "framework.yml has no base job"
    return ci_map.commands("framework-base")


@ci_map.needs_workflows
class BaseBuildJob(unittest.TestCase):
    @ci_map.needs_tomllib
    def test_build_requires_the_verified_zephyr_gate(self):
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", base_commands())

    @ci_map.needs_tomllib
    def test_build_targets_the_rt1060_evkb_qspi_board(self):
        self.assertEqual(BOARD, ci_map.job_env("framework-base")["BOARD"])
        self.assertIn('-b "$BOARD"', base_commands())

    @ci_map.needs_tomllib
    def test_job_checks_the_binary_and_its_metadata(self):
        commands = base_commands()
        self.assertIn("zephyr.bin", commands)
        self.assertIn("zephyr.meta", commands)

    @ci_map.needs_tomllib
    def test_every_firmware_build_requires_the_gate(self):
        # The framework's workflows; Crux's own workflows have the tests of tests/build.
        runs = []
        for path in sorted(WORKFLOWS.glob("framework*.yml")):
            data = yaml.safe_load(path.read_text())
            for name, job in data["jobs"].items():
                for step in job["steps"]:
                    runs.append((f"{path.name} job {name}", step.get("run", "")))
        runs += [(f"checks.toml check {c['id']}", c["run"]) for c in ci_map.checks()]
        runs.append(("scripts/ci/budget.sh", ci_map.BUDGET.read_text()))
        for where, run in runs:
            if "west build" in run and "-t rom_report" not in run and "-t ram_report" not in run:
                self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", run, where)
        # The Budget script also builds with rom_report and ram_report; its board build has the gate.
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", ci_map.BUDGET.read_text())

    def test_no_workflow_uploads_build_output(self):
        for path in sorted(WORKFLOWS.glob("framework*.yml")):
            data = yaml.safe_load(path.read_text())
            for name, job in data["jobs"].items():
                for step in job["steps"]:
                    uses = step.get("uses", "")
                    self.assertNotIn(
                        "upload-artifact", uses, f"{path.name} job {name} uploads output"
                    )


class BaseApplication(unittest.TestCase):
    def test_the_crux_module_switch_is_never_turned_off(self):
        # The baseline gate lives in the Crux module. Turning it off would turn the gate off.
        text = (ROOT / "tests" / "framework" / "fixture" / "image" / "prj.conf").read_text()
        self.assertNotIn("CONFIG_CRUX_MODULE=n", text)
        self.assertNotIn("# CONFIG_CRUX_MODULE is not set", text)

    def test_application_is_named_for_this_repository(self):
        cmake = (ROOT / "tests" / "framework" / "fixture" / "image" / "CMakeLists.txt").read_text()
        self.assertIn("project(crux_framework_fixture_image)", cmake)
        self.assertNotIn("product_x", cmake)

    def test_application_links_only_public_crux_targets_and_the_framework(self):
        cmake = (ROOT / "tests" / "framework" / "fixture" / "image" / "CMakeLists.txt").read_text()
        links = [line for line in cmake.splitlines() if "target_link_libraries" in line]
        self.assertTrue(links)
        for line in links:
            # crux::framework is the interface header of the framework module of this repository.
            self.assertTrue("crux::" in line or "crux::framework" in line, line)


class FrameworkImageFunction(unittest.TestCase):
    """crux_framework_image() of framework/CMakeLists.txt adds the web route table to `app`."""

    def function_body(self):
        text = (ROOT / "framework" / "CMakeLists.txt").read_text()
        start = text.index("function(crux_framework_image)")
        return text[start:text.index("endfunction()", start)]

    def test_the_target_that_compiles_the_route_table_links_the_web_api(self):
        # The generated route table includes <crux/web.h>; without the public web target on `app`
        # the base image and its native_sim scenario do not compile.
        body = self.function_body()
        code = "\n".join(line.split("#", 1)[0] for line in body.splitlines())
        self.assertIn("management.cmake", code)
        self.assertIn("target_link_libraries(app PRIVATE crux::web)", code)
        self.assertLess(code.index("management.cmake"), code.index("crux::web"))


if __name__ == "__main__":
    unittest.main()
