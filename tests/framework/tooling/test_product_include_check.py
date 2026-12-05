# SPDX-License-Identifier: Apache-2.0
"""Checks that CI runs the Crux product include check from this tree.

The checker templates/product/check_domain_includes.py and the style kit wrapper are files of this
repository (ADR-0032), so the Boundary check job runs them in place: no download, no pinned commit
and no pinned hash. These tests read the map file only.
"""

import pathlib
import unittest

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
CHECKER = "templates/product/check_domain_includes.py"
WRAPPER = "templates/product/style/check-includes.sh"
PIN_NAMES = ("CHECK_COMMIT", "CHECK_SHA256", "KIT_COMMIT", "CHECKER_SHA256", "WRAPPER_SHA256")


@ci_map.needs_tomllib
class InTreeIncludeChecks(unittest.TestCase):
    def test_the_product_include_check_runs_the_checker_of_this_tree(self):
        self.assertEqual(f"python3 scripts/framework/check_include_domains.py --checker {CHECKER}\n",
                         ci_map.run("product-include-check"))

    def test_the_kit_include_check_runs_the_wrapper_of_this_tree(self):
        self.assertEqual(f"python3 scripts/framework/check_include_domains.py --wrapper {WRAPPER}\n",
                         ci_map.run("kit-include-check"))

    def test_both_files_are_in_the_tree(self):
        for name in (CHECKER, WRAPPER):
            self.assertTrue((ROOT / name).is_file(), name)

    def test_no_check_downloads_or_pins_the_files(self):
        for check in ci_map.checks():
            with self.subTest(check["id"]):
                self.assertNotIn("raw.githubusercontent.com/wonny-labs/crux", check["run"])
                for name in PIN_NAMES:
                    self.assertNotIn(name, check["run"])
        for job in ("framework-boundary", "framework-devcontainer"):
            env = ci_map.job_env(job)
            for name in PIN_NAMES:
                self.assertNotIn(name, env, f"{job}: {name}")

    @ci_map.needs_workflows
    def test_the_workflow_sets_no_pins(self):
        workflow = (ROOT / ".github" / "workflows" / "framework.yml").read_text()
        for name in PIN_NAMES:
            self.assertNotIn(name, workflow)
        self.assertNotIn("include-check-pins", workflow)

    def test_the_jenkins_runner_exports_no_pins(self):
        run_job = (ROOT / "scripts" / "ci" / "jenkins" / "run-job.sh").read_text()
        self.assertNotIn("include-check-pins", run_job)
        for name in PIN_NAMES:
            self.assertNotIn(name, run_job)


@ci_map.needs_tomllib
class NoCheckAtTheCruxRoot(unittest.TestCase):
    """The framework is part of Crux (ADR-0032). The product include check covers the framework's
    files, so no check may run the checker with --product . over the whole Crux checkout."""

    def test_no_check_runs_the_checker_over_the_crux_root(self):
        for check in ci_map.checks():
            with self.subTest(check["id"]):
                self.assertNotRegex(check["run"], r"--product\s+\.(\s|$)")


if __name__ == "__main__":
    unittest.main()
