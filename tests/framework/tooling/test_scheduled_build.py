# SPDX-License-Identifier: Apache-2.0
"""Checks the scheduled (nightly) jobs of the framework: they are read-only, publish nothing and
keep the pinned tool versions and the gate of the base build.

Before the import into Crux, scheduled-main.yml ran three nightly jobs. Two of them, the product
integration check and the application template check, are now jobs of framework.yml, which
Crux's ci.yml calls on its daily schedule. The third, a build against Crux main, went with the
import, because the framework now builds in the same tree as Crux on every pull request and merge
(owner approval A6, 12-01): its checks of the base build live on in the base job, which these tests
check instead.
"""

import pathlib
import re
import unittest

import yaml

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
WORKFLOWS = ROOT / ".github" / "workflows"
PATH = WORKFLOWS / "framework.yml"
NIGHTLY_JOBS = ("product-integration", "template")


def load(path):
    return yaml.safe_load(path.read_text())


def triggers(data):
    # PyYAML reads the key `on` as the boolean True.
    return data.get("on", data.get(True))


@ci_map.needs_workflows
@ci_map.needs_tomllib
class ScheduledJobs(unittest.TestCase):
    def setUp(self):
        self.data = load(PATH)
        self.jobs = {name: self.data["jobs"][name] for name in NIGHTLY_JOBS}

    def test_crux_ci_runs_them_daily_and_on_manual_dispatch(self):
        ci = load(WORKFLOWS / "ci.yml")
        on = triggers(ci)
        self.assertEqual(1, len(on["schedule"]))
        self.assertRegex(on["schedule"][0]["cron"], r"^\d+ \d+ \* \* \*$")
        self.assertIn("nightly", on["workflow_dispatch"]["inputs"]["tier"]["options"])
        self.assertEqual("./.github/workflows/framework.yml", ci["jobs"]["framework"]["uses"])

    def test_their_checks_run_in_the_nightly_tier_only(self):
        for name in NIGHTLY_JOBS:
            for check in ci_map.checks(name):
                with self.subTest(job=name, check=check["id"]):
                    self.assertEqual(["nightly"], check.get("tiers"))

    def test_permissions_are_read_only_and_nothing_is_published(self):
        self.assertEqual({"contents": "read"}, self.data["permissions"])
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                self.assertNotIn("permissions", job)
                for step in job["steps"]:
                    uses = step.get("uses", "")
                    self.assertNotIn("upload-artifact", uses)
                    self.assertNotIn("gh-release", uses)
                    run = step.get("run", "")
                    for word in ("gh release", "git push", "git tag", "secrets.", "github.token"):
                        self.assertNotIn(word, run)
                for check in ci_map.checks(name):
                    for word in ("gh release", "git push", "git tag", "git commit"):
                        self.assertNotIn(word, check["run"], check["id"])
        self.assertNotIn("secrets.", PATH.read_text())

    def test_the_only_token_is_the_automatic_one_for_the_sdk_install(self):
        text = PATH.read_text()
        tokens = re.findall(r"\$\{\{ *(?:github\.token|secrets\.\w+) *\}\}", text)
        self.assertEqual({"${{ github.token }}"}, set(tokens))
        for line in text.splitlines():
            if "${{ github.token }}" in line:
                self.assertEqual("GH_TOKEN: ${{ github.token }}", line.strip())

    def test_each_writes_a_summary_last_whatever_the_result(self):
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                summary_steps = [s for s in job["steps"] if "job.status" in s.get("run", "")]
                self.assertEqual(1, len(summary_steps))
                # A pull request or merge run plans no nightly check and writes no summary.
                self.assertEqual("always() && steps.plan.outputs.checks != '0'", summary_steps[0]["if"])
                self.assertIn("GITHUB_STEP_SUMMARY", summary_steps[0]["run"])
                self.assertIs(job["steps"][-1], summary_steps[0])

    def test_tool_versions_and_runner_match_the_base_job(self):
        base = self.data["jobs"]["base"]
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                commands = "\n".join(step.get("run", "") for step in job["steps"])
                self.assertIn("cmake==3.28.4 ninja==1.11.1 west==1.5.0", commands)
                self.assertEqual(base["runs-on"], job["runs-on"])
                self.assertEqual("ubuntu-24.04", job["runs-on"])


@ci_map.needs_tomllib
class BaseBuildReplacesTheBuildAgainstMain(unittest.TestCase):
    """The checks that the build against Crux main ran, as the base job runs them on every change."""

    def test_pins_are_reported_after_the_fetch(self):
        self.assertIn("west update", ci_map.prepare_branch("framework-pins"))
        self.assertIn("west crux-pins", ci_map.run("pins-contract"))

    def test_base_builds_with_the_gate_required_after_the_project_list_check(self):
        commands = ci_map.commands("framework-base")
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", commands)
        self.assertIn("conf/base.conf", commands)
        self.assertIn("boards/net.overlay;boards/management.overlay;boards/retained.overlay", commands)
        # The Mbed TLS group is switched on only after the project list is checked.
        self.assertLess(commands.index("--mode default"), commands.index("+crux-secure-management"))
        self.assertLess(commands.index("+crux-secure-management"), commands.index("--mode mbed --baseline"))
        self.assertLess(commands.index("--mode mbed --baseline"), commands.index("west build"))

    def test_the_resolved_base_configuration_and_outputs_are_checked(self):
        ids = ci_map.ids("framework-base")
        for check in ("base-build", "base-outputs", "base-config"):
            self.assertIn(check, ids)
        self.assertLess(ids.index("base-build"), ids.index("base-outputs"))
        self.assertLess(ids.index("base-build"), ids.index("base-config"))


if __name__ == "__main__":
    unittest.main()
