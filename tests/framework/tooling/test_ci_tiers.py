# SPDX-License-Identifier: Apache-2.0
"""Check the framework jobs of the CI map file scripts/ci/checks.toml (the jobs named framework-*) and
the thin CI files that run them: .github/workflows/framework.yml and the framework stages of the root
Jenkinsfile. tests/build/test_ci_tiers.py holds the rules of the selector and runner scripts/ci/tiers.py,
which every job shares.

The rules held here:

- the full tier runs exactly the recorded framework checks under the path scopes of their jobs, and
  removing one fails this test;
- a fast run falls back to the full tier whenever the selector is unsure: an unknown path, a CI,
  build, script or shared configuration file, too many components, an unknown or empty change;
- a documentation-only change runs only the documentation readers, in the fast and in the full tier;
- a fast run is never larger than the full run of the same change, and within a job it runs a
  prefix of the full run, so that a check never runs without the checks before it;
- every job has a GitHub job and a Jenkins stage that only call the repository scripts.

The selector needs Python 3.11 or later (tomllib); on an older Python this module skips.
"""

import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap
import unittest
import xml.etree.ElementTree as ET

import yaml

import ci_map

REPO = Path(__file__).resolve().parents[3]
TIERS_PATH = REPO / "scripts/ci/tiers.py"
MANIFEST = REPO / "scripts/ci/checks.toml"
WORKFLOWS = REPO / ".github/workflows"


def load_tiers():
    if sys.version_info < (3, 11):
        return None
    spec = importlib.util.spec_from_file_location("ci_tiers", TIERS_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules["ci_tiers"] = module
    spec.loader.exec_module(module)
    return module


tiers = load_tiers()
needs_selector = unittest.skipIf(tiers is None, "scripts/ci/tiers.py needs Python 3.11 or later")

# The checks of the full tier, by job, in run order. Remove an id only with an approved change that
# removes the check, and say so in the pull request.
BUDGET = {f"framework-budget-{c}": [f"budget-{c}"] for c in ("minimal",)}
EXPECTED_FULL = {
    # The secret scan and the retired-name check (B-4) read the whole repository: they run in the
    # Crux jobs secret-scan and host (tests/build/test_ci_tiers.py).
    "framework-tooling": ["tooling-tests", "spdx", "template-check"],
    "framework-pins": ["pins-contract", "pins-mbed-default", "pins-mbed-group-on", "pins-negative-unnarrowed-import",
             "pins-negative-pin-without-reason"],
    "framework-host-OFF": ["host-tests-sanitize-off"],
    "framework-host-ON": ["host-tests-sanitize-on"],
    "framework-boundary": ["boundary-check", "product-include-check", "kit-include-check", "board-name-check"],
    "framework-patch-style": ["patch-style-fetch-zephyr", "framework-patch-style"],
    "framework-minimal": ["minimal-build", "minimal-outputs"],
    "framework-base": ["base-mbed-default", "base-mbed-group-on", "base-mbed-fetch", "base-sdk", "base-native-sim",
             "base-native-sim-report", "base-native-sim-interactive-report", "static-analysis-zephyr",
             "base-prerequisite-refused", "base-settings-file-sources", "base-build", "base-outputs",
             "base-config", "base-tls-policy", "base-symbols", "base-sbom", "base-measurement-build",
             "crash-dump-board-build", "update-image-native-sim", "update-image-board-build", "native-sim-coverage"],
    # The format check of every C file is the check format of the Crux job host (approved removal of
    # the duplicate framework-format).
    "framework-static": ["framework-static-analysis"],
    **BUDGET,
    "framework-budget-base": ["budget-base-mbed", "budget-base-sdk", "budget-base"],
    "framework-devcontainer": ["devcontainer-image", "devcontainer-tooling-tests", "devcontainer-format",
                     "devcontainer-static-analysis", "devcontainer-host-tests", "devcontainer-boundary-check",
                     "devcontainer-product-include-check", "devcontainer-mbed", "devcontainer-native-sim",
                     "devcontainer-base-build", "devcontainer-base-outputs", "devcontainer-base-config"],
    "framework-rebuild": ["rebuild-first-workspace", "rebuild-sdk", "rebuild-first-build", "rebuild-second-build",
                "rebuild-compare", "rebuild-not-done"],
    "framework-release": ["release-tool-tests", "release-pins", "release-freeze", "release-fresh-workspace",
                "release-sdk", "release-build", "release-parse-spdx", "release-assemble",
                "release-check-bundle", "release-print-manifest", "release-vulnerabilities",
                "release-sbom-scan", "release-not-done"],
    # The starter image: built, run and tested on every ready pull request (ADR-0032 M2), and its
    # build files and out-of-tree build are boundary check B-1.
    "framework-template": ["template-workspace", "template-build", "template-run", "template-test",
                           "template-joining-steps"],
}
# The job scheduled-main (a build against Crux main) went with the import of the framework into
# Crux: the framework now builds in the same tree as Crux on every change (owner approval A6, 12-01).
EXPECTED_NIGHTLY_ONLY = {
    "framework-product-integration": ["product-integration-workspace", "product-integration-build",
                                      "product-integration-run", "product-integration-sbom",
                                      "product-integration-vulnerabilities"],
}
# Checks of the nightly tier only, in a job that the full tier runs too, by job, in run order after
# the checks of the full tier.
EXPECTED_NIGHTLY_EXTRA = {
    "framework-host-OFF": ["host-fuzz"],
    "framework-base": ["base-vulnerabilities", "template-board-workspace", "template-board-build"],
}
# Checks of the full tier that run after the nightly checks of their job, by job, in run order: the
# coverage report runs last, so that its failure skips no other check.
EXPECTED_FULL_LAST = {
    "framework-base": ["native-sim-coverage"],
}
# Every framework job runs for every change except a documentation-only one while it is developed;
# the documentation readers of framework-tooling run for that too. Three jobs run only for the paths
# of their scope: the paths that they check, the CI folder, which holds their checks, and the workflow
# that runs them (a called workflow has no path filter: .github/workflows/ci.yml calls it for every
# change, and its ci-gate needs it).
PATH_FILTERED = {"framework-devcontainer", "framework-rebuild", "framework-release"}
SCOPES = {
    "framework-devcontainer": [".devcontainer/**", "scripts/bootstrap.sh", "scripts/bootstrap-zephyr.sh",
                               "west.yml", ".github/workflows/framework.yml", "scripts/ci/**"],
    "framework-rebuild": [".github/workflows/framework.yml", "scripts/framework/release/**", "scripts/ci/**",
                          "scripts/firmware_identity.py"],
    "framework-release": [".github/workflows/framework.yml", "scripts/framework/release/**", "west.yml",
                          "scripts/ci/**", "scripts/firmware_identity.py", "scripts/check-release-bundle.py",
                          "docs/schemas/release-manifest.schema.json"],
}
EVERY_CHANGE = {job for job in EXPECTED_FULL if job not in PATH_FILTERED}
# The workflow that runs the framework jobs of the map file.
WORKFLOW_JOBS = {
    "framework.yml": ["framework-tooling", "framework-pins", "framework-host-OFF", "framework-host-ON",
                      "framework-boundary", "framework-patch-style", "framework-minimal", "framework-base",
                      "framework-static", "framework-product-integration", "framework-template",
                      "framework-budget-minimal", "framework-budget-base", "framework-devcontainer",
                      "framework-rebuild", "framework-release"],
}
# The folder of the clone in the west workspace folder: the name of Crux, whose manifest names its
# own folder crux (self: path), so that the checks find Crux at ../crux as before the import.
CLONE = "crux"
# The west manifest of the framework jobs' workspace (scripts/ci/prepare-job.sh).
FRAMEWORK_MANIFEST = REPO / "scripts/ci/west-framework.yml"
# The framework checks that every fast run selects, and that a documentation-only change runs: the
# tooling tests, the SPDX headers and the template check (B-1), which also read documents.
DOCS_READERS = {"tooling-tests", "spdx", "template-check"}
C_CHECKS = {"framework-static-analysis", "patch-style-fetch-zephyr", "framework-patch-style"}
# The Twister run of tests/framework and the steps before it in the base job: a change of the
# framework sources that the scenarios build (product, management) runs them in the fast tier.
BASE_TWISTER = {"base-mbed-default", "base-mbed-group-on", "base-mbed-fetch", "base-sdk", "base-native-sim",
                "base-native-sim-report", "base-native-sim-interactive-report"}


def framework(checks):
    """The checks of the framework jobs; tests/build/test_ci_tiers.py holds the other jobs."""
    return [c for c in checks if c.job.startswith("framework-")]


def ids_of(checks):
    return [c.id for c in framework(checks)]


def by_job(checks):
    result = {}
    for check in framework(checks):
        result.setdefault(check.job, []).append(check.id)
    return result


def flat(jobs):
    return {i for ids in jobs.values() for i in ids}


def nightly_expected():
    """The checks of the nightly tier, by job: the full tier, the nightly-only jobs, and the nightly
    checks of jobs that the full tier runs too."""
    jobs = {job: list(ids) for job, ids in {**EXPECTED_FULL, **EXPECTED_NIGHTLY_ONLY}.items()}
    for job, ids in EXPECTED_NIGHTLY_EXTRA.items():
        last = EXPECTED_FULL_LAST.get(job, [])
        jobs[job] = [i for i in jobs[job] if i not in last] + ids + last
    return jobs


def workflow(name):
    return yaml.safe_load((WORKFLOWS / name).read_text())


def triggers(data):
    # PyYAML reads the key `on` as the boolean True.
    return data.get("on", data.get(True))


@needs_selector
class ManifestTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def plan(self, tier, changed):
        return tiers.plan(self.manifest, tier, changed).checks

    def test_the_full_tier_runs_every_recorded_check_in_order(self):
        self.assertEqual(EXPECTED_FULL, by_job(self.plan("full", None)))

    def test_the_nightly_tier_adds_only_the_nightly_jobs(self):
        self.assertEqual(nightly_expected(), by_job(self.plan("nightly", None)))

    def test_the_nightly_tier_ignores_the_change(self):
        self.assertEqual(self.plan("nightly", None), self.plan("nightly", ["docs/framework/a.md"]))

    def test_the_real_map_file_plans_without_running_anything(self):
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(("GITHUB_", "CHANGE_", "JENKINS_", "CRUX_CI_"))}
        env["CRUX_CI_PYTHON"] = sys.executable
        jobs = [argument for job in self.manifest.jobs if job.startswith("framework-") for argument in ("--job", job)]
        result = subprocess.run([str(REPO / "scripts/ci/run-tier.sh"), "nightly", "--plan", *jobs], cwd=REPO,
                                env=env, capture_output=True, text=True, check=False)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(len(flat(nightly_expected())),
                         len([line for line in result.stdout.splitlines() if ": " in line and not line.startswith("Tier")]))

    def test_every_job_has_checks_and_every_check_runs_in_full_or_nightly(self):
        jobs = {job for job in self.manifest.jobs if job.startswith("framework-")}
        self.assertEqual(jobs, set(EXPECTED_FULL) | set(EXPECTED_NIGHTLY_ONLY))
        everything = flat(nightly_expected())
        self.assertEqual(everything, {c.id for c in framework(self.manifest.checks)})

    def test_every_fast_component_exists(self):
        for check in framework(self.manifest.checks):
            if isinstance(check.fast, list):
                with self.subTest(check=check.id):
                    self.assertLessEqual(set(check.fast), set(self.manifest.components))

    def test_no_check_is_advisory_and_none_hides_a_failure(self):
        for check in framework(self.manifest.checks):
            with self.subTest(check=check.id):
                self.assertFalse(check.advisory)
                self.assertNotIn("continue-on-error", check.run)

    def test_no_check_names_a_github_value_that_another_ci_system_lacks(self):
        # A check may write the GitHub job summary when it exists, and must work without it.
        for check in framework(self.manifest.checks):
            with self.subTest(check=check.id):
                self.assertNotIn("${{", check.run)
                self.assertNotIn("GITHUB_WORKSPACE", check.run)
                self.assertNotIn("GITHUB_EVENT", check.run)
                for summary in re.findall(r"\$\{GITHUB_STEP_SUMMARY[^}]*\}|\$GITHUB_STEP_SUMMARY\b", check.run):
                    self.assertEqual("${GITHUB_STEP_SUMMARY:-/dev/stdout}", summary)
                for temp in re.findall(r"\$\{RUNNER_TEMP[^}]*\}|\$RUNNER_TEMP\b", check.run):
                    self.assertEqual("${RUNNER_TEMP:-/tmp}", temp)

    def test_every_check_that_uses_the_workspace_moves_there_first(self):
        for check in framework(self.manifest.checks):
            if re.search(r"(?<![\w/.-])crux/", check.run) and check.job != "framework-devcontainer":
                with self.subTest(check=check.id):
                    first = [line for line in check.run.splitlines() if line and not line.startswith("#")]
                    moves = [line for line in first if line.startswith("cd ")]
                    self.assertTrue(moves, "a check that names crux/ runs from the workspace")

    def test_no_check_names_the_old_clone_folder(self):
        for check in framework(self.manifest.checks):
            with self.subTest(check=check.id):
                self.assertNotIn("crux-controller", check.run)

    def test_every_workspace_of_a_check_is_the_framework_workspace(self):
        # A plain `west init -l crux` would read Crux's west.yml, whose optional group of the Mbed
        # modules also holds the wolf projects; the framework manifest blocks them by name.
        for check in framework(self.manifest.checks):
            for line in check.run.splitlines():
                if "west init" in line and not line.lstrip().startswith("#"):
                    with self.subTest(check=check.id, line=line):
                        self.assertIn("--mf ", line)

    def test_every_board_build_requires_the_verified_zephyr_gate(self):
        for check in framework(self.manifest.checks):
            if "west build -p always" in check.run:
                with self.subTest(check=check.id):
                    self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", check.run)
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", ci_map.BUDGET.read_text())


@needs_selector
class FullTierScopeTest(unittest.TestCase):
    """The full tier keeps the path scopes of the jobs and skips documentation-only changes."""

    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def jobs(self, changed):
        return set(by_job(tiers.plan(self.manifest, "full", changed).checks))

    def test_a_documentation_change_runs_only_the_documentation_readers(self):
        # No framework build for a documentation-only change while it is developed; after a merge
        # every job runs.
        plan = tiers.plan(self.manifest, "full", ["docs/framework/glossary.md", "README.md"])
        self.assertEqual(DOCS_READERS, set(ids_of(plan.checks)))
        merged = tiers.plan(self.manifest, "full", ["docs/framework/glossary.md"], "post-merge")
        self.assertEqual(EVERY_CHANGE, set(by_job(merged.checks)))

    def test_a_source_change_runs_ci_and_budget_but_not_the_path_filtered_jobs(self):
        self.assertEqual(EVERY_CHANGE, self.jobs(["tests/framework/fixture/image/src/policy.c"]))

    def test_a_release_change_also_runs_the_rebuild_and_the_release_dry_run(self):
        self.assertEqual(EVERY_CHANGE | {"framework-rebuild", "framework-release"},
                         self.jobs(["scripts/framework/release/assemble_bundle.py"]))

    def test_a_change_of_the_shared_release_tools_runs_their_dry_runs(self):
        # The release checker and its schema serve Crux and the framework; the identity module serves both
        # dry runs.
        self.assertEqual(EVERY_CHANGE | {"framework-rebuild", "framework-release"},
                         self.jobs(["scripts/firmware_identity.py"]))
        self.assertEqual(EVERY_CHANGE | {"framework-release"}, self.jobs(["scripts/check-release-bundle.py"]))
        # The schema is under docs/, so only the documentation readers and its dry run take it.
        self.assertEqual({"framework-tooling", "framework-release"},
                         self.jobs(["docs/schemas/release-manifest.schema.json"]))

    def test_a_manifest_change_runs_the_dev_container_and_the_release_dry_run(self):
        self.assertEqual(EVERY_CHANGE | {"framework-devcontainer", "framework-release"}, self.jobs(["west.yml"]))

    def test_a_dev_container_change_runs_the_dev_container_job(self):
        for path in (".devcontainer/Dockerfile", "scripts/bootstrap.sh", "scripts/bootstrap-zephyr.sh"):
            with self.subTest(path=path):
                self.assertEqual(EVERY_CHANGE | {"framework-devcontainer"}, self.jobs([path]))

    def test_a_change_of_the_checks_runs_every_path_filtered_job(self):
        self.assertEqual(set(EXPECTED_FULL), self.jobs(["scripts/ci/checks.toml"]))
        self.assertEqual(set(EXPECTED_FULL), self.jobs([".github/workflows/framework.yml"]))

    def test_an_unknown_change_runs_every_full_check(self):
        self.assertEqual(flat(EXPECTED_FULL), set(ids_of(tiers.plan(self.manifest, "full", None).checks)))

    @ci_map.needs_workflows
    def test_each_scope_is_the_former_path_filter_of_its_workflow_and_the_checks_folder(self):
        self.assertEqual(PATH_FILTERED, {s for s in self.manifest.scopes if s.startswith("framework-")})
        for job in sorted(PATH_FILTERED):
            with self.subTest(job=job):
                self.assertEqual(sorted(SCOPES[job]), sorted(self.manifest.scopes[job]))
                self.assertIn(".github/workflows/framework.yml", self.manifest.scopes[job])
                self.assertIn("scripts/ci/**", self.manifest.scopes[job])
        # The scope is the only filter: a path filter on a called workflow does not apply.
        for trigger in triggers(workflow("framework.yml")).values():
            self.assertNotIn("paths", trigger or {})


@needs_selector
class FastTierTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def fast(self, changed):
        return tiers.plan(self.manifest, "fast", changed)

    def full(self, changed):
        return tiers.plan(self.manifest, "full", changed)

    def ids(self, changed):
        result = self.fast(changed)
        self.assertFalse(result.fallback, result.reason)
        return set(ids_of(result.checks))

    def framework_components(self):
        return [(name, patterns) for name, patterns in self.manifest.components.items()
                if name.startswith("framework-")]

    def assert_falls_back(self, changed):
        result = self.fast(changed)
        self.assertTrue(result.fallback, f"{changed} must fall back to the full tier")
        self.assertEqual(self.full(changed).checks, result.checks)

    def test_unsure_changes_fall_back_to_the_full_tier(self):
        cases = [
            ["new_area/source.c"],
            ["CODEOWNERS"],
            [".github/workflows/framework.yml"],
            ["Jenkinsfile"],
            ["scripts/ci/checks.toml"],
            ["scripts/ci/tiers.py"],
            ["scripts/framework/check_boundary.py"],
            ["scripts/framework/framework_trees.py"],
            ["scripts/framework/build-board.sh"],
            ["west.yml"],
            ["tests/framework/fixture/image/CMakeLists.txt"],
            ["tests/framework/fixture/image/Kconfig"],
            ["tests/framework/fixture/image/prj.conf"],
            ["tests/framework/fixture/image/conf/net.conf"],
            ["tests/framework/fixture/image/boards/net.overlay"],
            ["tests/framework/fixture/image/boards/mimxrt1060_evk_mimxrt1062_qspi_B.conf"],
            ["framework/compose/CMakeLists.txt"],
            ["framework/management/management.cmake"],
            ["tests/native_sim/workload/prj.conf"],
            ["tests/native_sim/workload/CMakeLists.txt"],
            ["tests/framework/host/CMakeLists.txt"],
            ["tests/framework/fixture/image/budgets/limits.json"],
            ["scripts/framework/budgets/collect.py"],
            [".devcontainer/Dockerfile"],
            [".vscode/settings.json"],
            [".clang-format"],
            [".clang-tidy"],
            ["tests/framework/fixture/image/src/policy.c", "new_area/b.c"],
        ]
        for changed in cases:
            with self.subTest(changed=changed):
                self.assert_falls_back(changed)

    def test_a_change_touching_many_components_falls_back(self):
        self.assert_falls_back(["tests/framework/fixture/image/src/a.c", "tests/framework/host/test_a.c", "tests/native_sim/workload/src/a.c",
                                "tests/framework/tooling/test_x.py"])

    def test_an_unknown_or_empty_change_falls_back(self):
        self.assert_falls_back(None)
        self.assert_falls_back([])

    def test_a_documentation_change_runs_only_the_documentation_readers(self):
        self.assertEqual(DOCS_READERS, self.ids(["docs/framework/glossary.md", "README.md", "docs/framework/findings/README.md"]))

    def test_a_tooling_test_or_release_change_runs_only_the_tooling_tests(self):
        self.assertEqual(DOCS_READERS, self.ids(["tests/framework/tooling/test_docs.py"]))
        self.assertEqual(DOCS_READERS, self.ids(["scripts/framework/release/assemble_bundle.py"]))

    def test_a_product_source_change_runs_the_quick_checks_and_no_board_build(self):
        # A change of a product source runs the host tests, the boundary checks, the C checks and the
        # Twister run of tests/framework, which builds the framework sources from the module.
        ids = self.ids(["tests/framework/fixture/image/src/policy.c", "docs/framework/architecture.md"])
        expected = (DOCS_READERS | C_CHECKS
                    | {"host-tests-sanitize-off", "host-tests-sanitize-on"}
                    | set(EXPECTED_FULL["framework-boundary"]) | BASE_TWISTER)
        self.assertEqual(expected, ids)
        self.assertEqual([], [i for i in ids if i.endswith("-build")])

    def test_a_scenario_change_runs_twister_and_no_board_build(self):
        # The coverage report of the scenarios runs in the full tier only.
        ids = self.ids(["tests/framework/base/src/test_base.c"])
        base = [i for i in EXPECTED_FULL["framework-base"] if i not in ("base-build", "base-outputs", "base-config",
                                                               "base-tls-policy", "base-symbols", "base-sbom",
                                                               "base-measurement-build", "crash-dump-board-build",
                                                               "update-image-native-sim",
                                                               "update-image-board-build", "native-sim-coverage")]
        self.assertEqual(DOCS_READERS | C_CHECKS | set(base), ids)

    def test_a_host_test_change_runs_the_host_tests(self):
        ids = self.ids(["tests/framework/host/test_policy.c"])
        self.assertEqual(
            DOCS_READERS | C_CHECKS | {"host-tests-sanitize-off", "host-tests-sanitize-on"},
            ids)

    def test_a_management_change_runs_the_boundary_checks_and_no_board_build(self):
        ids = self.ids(["framework/management/management_page.c"])
        expected = DOCS_READERS | C_CHECKS | set(EXPECTED_FULL["framework-boundary"]) | BASE_TWISTER
        self.assertEqual(expected, ids)

    def test_a_fast_run_is_never_larger_than_the_full_run_and_keeps_its_order(self):
        for name, patterns in self.framework_components():
            changed = [patterns[0].replace("**", "x/y.c")]
            with self.subTest(component=name):
                fast = framework(self.fast(changed).checks)
                full = framework(self.full(changed).checks)
                self.assertLessEqual(set(fast), set(full))
                order = ids_of(full)
                self.assertEqual(sorted(order.index(c.id) for c in fast), [order.index(c.id) for c in fast])

    def test_within_a_job_a_fast_run_runs_a_prefix_of_the_full_run(self):
        # A check may rely on what the checks before it in its job did (a fetch, a build), so a fast
        # run never skips a check and runs a later one of the same job.
        for name, patterns in self.framework_components():
            changed = [patterns[0].replace("**", "x/y.c")]
            fast = by_job(self.fast(changed).checks)
            full = by_job(self.full(changed).checks)
            for job, ids in fast.items():
                with self.subTest(component=name, job=job):
                    self.assertEqual(full[job][: len(ids)], ids)

    def test_every_fast_component_selects_less_than_the_full_tier(self):
        for name, patterns in self.framework_components():
            changed = [patterns[0].replace("**", "x/y.c")]
            with self.subTest(component=name):
                self.assertLess(len(self.fast(changed).checks), len(self.full(changed).checks))

    def test_the_fallback_names_its_reason(self):
        self.assertIn("scripts/framework/check_boundary.py", self.fast(["scripts/framework/check_boundary.py"]).reason)
        self.assertIn("new_area/source.c", self.fast(["new_area/source.c"]).reason)


def git(directory, *arguments):
    return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                           "-c", "commit.gpgsign=false", "-c", "init.defaultBranch=main", *arguments],
                          cwd=directory, check=True, capture_output=True, text=True).stdout.strip()


def commit(directory, files):
    for name, text in files.items():
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    git(directory, "add", "-A")
    git(directory, "commit", "-q", "--allow-empty", "-m", "change")
    return git(directory, "rev-parse", "HEAD")


# --- the CI files ---------------------------------------------------------------------------------

PLAN = "Plan the checks of this tier"
RUN = "Run the checks of this tier"
PLANNED = "steps.plan.outputs.checks != '0'"
# The steps of a workflow job that are not checks: the runner's set-up and the job summary.
SETUP_STEPS = {"Install PyYAML", "Install host packages", "Install pinned build tools", "Install the pinned tools",
               "Restore the Zephyr SDK", "Prepare the workspace", "Write the result summary", PLAN, RUN}


def job_id_of(step_run):
    match = re.search(r'--job (?:"([^"]+)"|(\S+))', step_run)
    return (match.group(1) or match.group(2)) if match else None


@ci_map.needs_workflows
class WorkflowTest(unittest.TestCase):
    """A workflow job only sets up its runner and calls the repository scripts."""

    def jobs(self):
        for name, job_ids in WORKFLOW_JOBS.items():
            for job_id, job in workflow(name)["jobs"].items():
                yield name, job_id, job

    def matrix_jobs(self, job):
        """The jobs of the map file that a workflow job runs, with its matrix expanded."""
        run = next(s["run"] for s in job["steps"] if s.get("name") == RUN)
        target = job_id_of(run)
        matrix = job.get("strategy", {}).get("matrix", {})
        for key, values in matrix.items():
            token = "${{ matrix.%s }}" % key
            if token in target:
                return [target.replace(token, str(value)) for value in values]
        return [target]

    def test_every_map_job_runs_in_exactly_one_workflow_job(self):
        seen = {}
        for name, job_id, job in self.jobs():
            for target in self.matrix_jobs(job):
                seen.setdefault(target, []).append(f"{name}:{job_id}")
        expected = {job for jobs in WORKFLOW_JOBS.values() for job in jobs}
        self.assertEqual(expected, set(seen))
        for target, where in seen.items():
            self.assertEqual(1, len(where), (target, where))
        for name, jobs in WORKFLOW_JOBS.items():
            with self.subTest(workflow=name):
                found = [t for _, job in workflow(name)["jobs"].items() for t in self.matrix_jobs(job)]
                self.assertEqual(sorted(jobs), sorted(found))

    def test_every_step_is_set_up_or_the_tier(self):
        for name, job_id, job in self.jobs():
            for step in job["steps"]:
                with self.subTest(workflow=name, job=job_id, step=step.get("name", step.get("uses"))):
                    if "uses" in step:
                        self.assertRegex(step["uses"], r"^actions/(checkout|setup-python|cache)@v\d$")
                    else:
                        self.assertIn(step["name"], SETUP_STEPS)

    def test_the_plan_runs_first_and_every_later_step_waits_for_it(self):
        for name, job_id, job in self.jobs():
            with self.subTest(workflow=name, job=job_id):
                names = [s.get("name", s.get("uses")) for s in job["steps"]]
                plan = names.index(PLAN)
                self.assertTrue(all(s.get("uses", "").startswith(("actions/checkout", "actions/setup-python"))
                                    for s in job["steps"][:plan]))
                for step in job["steps"][plan + 1:]:
                    if step.get("name") == "Write the result summary":
                        continue
                    self.assertEqual(PLANNED, step.get("if"), step.get("name", step.get("uses")))

    def test_the_tier_and_the_preparation_call_only_the_repository_scripts(self):
        target = r'(?P<q>"?)(?P<job>[\w${}. -]+)(?P=q)'
        for name, job_id, job in self.jobs():
            steps = {s.get("name"): s for s in job["steps"]}
            with self.subTest(workflow=name, job=job_id):
                run = re.fullmatch(r'scripts/ci/run-tier\.sh "\$TIER" --job ' + target, steps[RUN]["run"].strip())
                self.assertIsNotNone(run, steps[RUN]["run"])
                self.assertEqual(CLONE, steps[RUN]["working-directory"])
                plan = steps[PLAN]["run"]
                self.assertIn(f'scripts/ci/run-tier.sh "$TIER" --job {run.group(0).split("--job ")[1]} --plan', plan)
                self.assertIn(f'scripts/ci/run-tier.sh "$TIER" --job {run.group(0).split("--job ")[1]} --count', plan)
                if "Prepare the workspace" in steps:
                    prepare = steps["Prepare the workspace"]
                    self.assertEqual(f'scripts/ci/prepare-job.sh {run.group(0).split("--job ")[1]}',
                                     prepare["run"].strip())
                    self.assertEqual(CLONE, prepare["working-directory"])

    def test_every_job_checks_out_the_history_into_the_workspace_folder(self):
        for name, job_id, job in self.jobs():
            with self.subTest(workflow=name, job=job_id):
                checkout = job["steps"][0]
                self.assertTrue(checkout["uses"].startswith("actions/checkout@"))
                self.assertEqual(CLONE, checkout["with"]["path"])
                # The selector compares the change with the merge base, so it needs the history.
                self.assertEqual(0, checkout["with"]["fetch-depth"])

    def test_the_tier_comes_from_the_event_or_the_manual_input(self):
        # Crux's ci.yml starts every run (pull request, merge, schedule, manual) and calls each
        # workflow with its manual tier and base; the event decides the tier when they are empty.
        ci_on = triggers(workflow("ci.yml"))
        self.assertIn("schedule", ci_on)
        self.assertEqual(["opened", "synchronize", "reopened", "ready_for_review"], ci_on["pull_request"]["types"])
        for name in WORKFLOW_JOBS:
            data = workflow(name)
            on = triggers(data)
            with self.subTest(workflow=name):
                self.assertEqual({"workflow_call", "workflow_dispatch"}, set(on))
                for trigger in ("workflow_call", "workflow_dispatch"):
                    self.assertEqual({"tier", "base"}, set(on[trigger]["inputs"]))
                self.assertEqual("string", on["workflow_call"]["inputs"]["tier"]["type"])
                self.assertEqual("", on["workflow_call"]["inputs"]["tier"]["default"])
                self.assertEqual("choice", on["workflow_dispatch"]["inputs"]["tier"]["type"])
                self.assertEqual({"fast", "full", "nightly"}, set(on["workflow_dispatch"]["inputs"]["tier"]["options"]))
                self.assertEqual("${{ inputs.base }}", data["env"]["CRUX_CI_BASE"])
                for job in data["jobs"].values():
                    self.assertEqual("${{ inputs.tier || 'auto' }}", job["env"]["TIER"])

    def test_only_older_runs_of_a_pull_request_are_cancelled(self):
        # A called workflow sees the caller's github.workflow, so a concurrency group of its own would
        # collide with Crux's ci.yml; ci.yml cancels the older runs of a pull request for all of them.
        ci = workflow("ci.yml")
        self.assertEqual("${{ github.event_name == 'pull_request' }}", ci["concurrency"]["cancel-in-progress"])
        for name in WORKFLOW_JOBS:
            with self.subTest(workflow=name):
                self.assertNotIn("concurrency", workflow(name))

    def test_crux_ci_calls_every_workflow_and_its_gate_needs_each_call(self):
        ci = workflow("ci.yml")["jobs"]
        calls = {job["uses"]: job_id for job_id, job in ci.items() if "uses" in job}
        for name in WORKFLOW_JOBS:
            with self.subTest(workflow=name):
                job_id = calls.get(f"./.github/workflows/{name}")
                self.assertIsNotNone(job_id, f"ci.yml does not call {name}")
                self.assertEqual(name.removesuffix(".yml"), job_id)
                self.assertEqual({"tier": "${{ inputs.tier }}", "base": "${{ inputs.base }}"}, ci[job_id]["with"])
                self.assertIn(job_id, ci["ci-gate"]["needs"])
        self.assertEqual(set(WORKFLOW_JOBS), {p.name for p in WORKFLOWS.glob("framework*.yml")})

    def test_each_workflow_is_named_for_its_file(self):
        # The Actions list shows the name; Crux's ci.yml is named ci.
        for name in WORKFLOW_JOBS:
            with self.subTest(workflow=name):
                self.assertEqual(name.removesuffix(".yml"), workflow(name)["name"])

    def test_no_job_is_skipped_by_a_condition(self):
        # A skipped job counts as success for ci-gate's needs only through the gate's rule; Crux's
        # gate fails on a skipped job, so a job with a condition would fail every run that skips it.
        for name, job_id, job in self.jobs():
            with self.subTest(workflow=name, job=job_id):
                self.assertNotIn("if", job)

    def test_no_workflow_uploads_an_artefact_or_asks_for_write_permission(self):
        for name in WORKFLOW_JOBS:
            text = (WORKFLOWS / name).read_text()
            with self.subTest(workflow=name):
                self.assertNotIn("upload-artifact", text)
                self.assertEqual({"contents": "read"}, workflow(name)["permissions"])

    def test_the_pinned_tools_of_the_workflows_are_those_of_the_jenkins_tools_list(self):
        # The Jenkins jobs take their tools from this list, so the two must agree.
        pins = dict(re.findall(r"^([A-Za-z0-9_.-]+)==(\S+)$",
                               (REPO / "scripts/ci/requirements-tools.txt").read_text(), re.MULTILINE))
        for name in WORKFLOW_JOBS:
            for tool, version in re.findall(r"\b(cmake|ninja|west|clang-format|pyyaml)==([\d.]+)",
                                            (WORKFLOWS / name).read_text()):
                with self.subTest(workflow=name, tool=tool):
                    self.assertEqual(pins[tool], version)


@ci_map.needs_tomllib
class PrepareJobTest(unittest.TestCase):
    """scripts/ci/prepare-job.sh knows every job and refuses another."""

    def test_every_job_of_the_map_file_has_a_branch(self):
        for job in ci_map.data()["jobs"]:
            with self.subTest(job=job):
                ci_map.prepare_branch(job)

    def test_an_unknown_job_and_a_wrong_folder_name_are_errors(self):
        result = subprocess.run(["bash", str(ci_map.PREPARE), "no-such-job"], capture_output=True, text=True)
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)
        with tempfile.TemporaryDirectory() as directory:
            copy = Path(directory) / "elsewhere" / "scripts" / "ci"
            copy.mkdir(parents=True)
            (copy / "prepare-job.sh").write_text(ci_map.PREPARE.read_text())
            result = subprocess.run(["bash", str(copy / "prepare-job.sh"), "framework-tooling"], capture_output=True, text=True)
            self.assertEqual(2, result.returncode)
            self.assertIn(CLONE, result.stderr)

    def test_the_build_jobs_fetch_the_workspace_and_install_the_sdk(self):
        for job in ("framework-minimal", "framework-budget-minimal"):
            with self.subTest(job=job):
                branch = ci_map.prepare_branch(job)
                self.assertIn("fetch_workspace", branch)
                self.assertIn("install_sdk", branch)

    def test_the_jobs_with_the_mbed_group_install_the_sdk_after_they_fetched_its_modules(self):
        for job, sdk in (("framework-base", "base-sdk"), ("framework-budget-base", "budget-base-sdk")):
            with self.subTest(job=job):
                branch = ci_map.prepare_branch(job)
                self.assertNotIn("install_sdk", branch)
                self.assertNotIn("group-filter", branch)
                ids = ci_map.ids(job)
                switch = next(i for i in ids if "+crux-secure-management" in ci_map.run(i))
                self.assertLess(ids.index(switch), ids.index(sdk))
                self.assertIn("scripts/ci/install-sdk.sh zephyr", ci_map.run(sdk))


class FrameworkWorkspaceTest(unittest.TestCase):
    """The framework jobs' west workspace: Crux's manifest without the wolf projects.

    Before the import, the framework's own manifest imported Crux with a name blocklist. Crux is
    now the manifest repository, so scripts/ci/west-framework.yml imports Crux's own
    west.yml through `self: import:` with the same blocklist.
    """

    WOLF = ["wolfssl", "wolfssh", "wolfpsa"]

    @classmethod
    def setUpClass(cls):
        cls.manifest = yaml.safe_load(FRAMEWORK_MANIFEST.read_text())["manifest"]
        cls.crux = yaml.safe_load((REPO / "west.yml").read_text())["manifest"]

    def test_it_imports_the_crux_manifest_without_the_wolf_projects(self):
        own = self.manifest["self"]
        self.assertEqual(CLONE, own["path"])
        self.assertEqual(self.crux["self"]["path"], own["path"])
        self.assertEqual("west.yml", own["import"]["file"])
        self.assertLessEqual(set(self.WOLF), set(own["import"]["name-blocklist"]))
        self.assertNotIn("name-allowlist", own["import"])

    def test_it_keeps_the_west_commands_of_crux(self):
        self.assertEqual(self.crux["self"]["west-commands"], self.manifest["self"]["west-commands"])

    def test_it_enables_no_optional_group(self):
        self.assertNotIn("group-filter", self.manifest)

    def test_picolibc_is_the_project_of_crux_and_always_active(self):
        # The native_sim scenarios need picolibc, which Crux keeps in an optional group that is off.
        # A self import takes its projects and group filter before this file's, so the import blocks
        # picolibc and this file lists it again without the group, at Crux's revision.
        self.assertIn("picolibc", self.manifest["self"]["import"]["name-blocklist"])
        crux = next(p for p in self.crux["projects"] if p["name"] == "picolibc")
        own = [p for p in self.manifest["projects"] if p["name"] == "picolibc"]
        self.assertEqual(1, len(own))
        self.assertEqual({k: v for k, v in crux.items() if k != "groups"}, own[0])
        self.assertEqual(["picolibc"], [p["name"] for p in self.manifest["projects"]])
        remotes = {r["name"]: r for r in self.crux["remotes"]}
        self.assertEqual([remotes[crux["remote"]]], self.manifest["remotes"])

    def test_prepare_job_initialises_the_workspace_with_it(self):
        text = ci_map.PREPARE.read_text()
        inits = [line.strip() for line in text.splitlines() if "west init" in line and not line.strip().startswith("#")]
        self.assertTrue(inits)
        for line in inits:
            self.assertEqual(f"west init -l --mf scripts/ci/west-framework.yml {CLONE}", line)

    @unittest.skipIf(importlib.util.find_spec("west") is None, "west is not installed")
    def test_west_resolves_it_without_the_wolf_projects(self):
        # Zephyr's import needs a clone of Zephyr, so the copy of Crux's manifest drops it; every
        # other project of Crux's manifest resolves as in CI.
        with tempfile.TemporaryDirectory() as directory:
            workspace = Path(directory)
            clone = workspace / CLONE
            (clone / "scripts/ci").mkdir(parents=True)
            crux = yaml.safe_load((REPO / "west.yml").read_text())
            for project in crux["manifest"]["projects"]:
                project.pop("import", None)
            crux["manifest"]["self"].pop("west-commands")
            (clone / "west.yml").write_text(yaml.safe_dump(crux, sort_keys=False))
            framework = yaml.safe_load(FRAMEWORK_MANIFEST.read_text())
            framework["manifest"]["self"].pop("west-commands")
            (clone / "scripts/ci/west-framework.yml").write_text(yaml.safe_dump(framework))
            git(clone, "init", "-q")
            west = [sys.executable, "-m", "west"]
            # The dev container sets ZEPHYR_BASE to its own workspace, and west then searches for the
            # workspace there and refuses to initialise this one; WEST_* settings could also point west
            # elsewhere. West here sees only the temporary workspace.
            env = {key: value for key, value in os.environ.items() if not key.startswith(("ZEPHYR_", "WEST_"))}

            def run(*arguments):
                result = subprocess.run([*west, *arguments], cwd=workspace, env=env, capture_output=True, text=True)
                self.assertEqual(0, result.returncode, result.stdout + result.stderr)
                return result.stdout

            run("init", "-l", "--mf", "scripts/ci/west-framework.yml", CLONE)

            def listing():
                out = run("list", "--all", "-f", "{name} {active}")
                return dict(line.split() for line in out.splitlines())

            default = listing()
            run("config", "--local", "manifest.group-filter", "--", "+crux-secure-management")
            mbed = listing()
        for name in self.WOLF:
            self.assertNotIn(name, default)
            self.assertNotIn(name, mbed)
        self.assertEqual("active", default["picolibc"])
        self.assertEqual("inactive", default["mbedtls"])
        self.assertEqual("active", mbed["mbedtls"])
        self.assertEqual("active", mbed["tf-psa-crypto"])
        self.assertEqual("inactive", mbed["reliance-edge"])


class ScriptRootTest(unittest.TestCase):
    """The scripts that find a folder by their own place climb to the right one from scripts/ci/."""

    # Script, and the folder it means: the repository root or the west workspace folder above it.
    TARGETS = {"check-patch-range.sh": REPO, "prepare-job.sh": REPO, "budget.sh": REPO.parent,
               "jenkins/run-job.sh": REPO}

    def test_each_climbs_to_its_folder(self):
        for name, target in self.TARGETS.items():
            path = REPO / "scripts/ci" / name
            with self.subTest(script=name):
                match = re.search(r'dirname "\$\{BASH_SOURCE\[0\]\}"\)((?:/\.\.)+)', path.read_text())
                self.assertIsNotNone(match)
                self.assertEqual(target, (path.parent / match.group(1).lstrip("/")).resolve())

    def test_prepare_job_accepts_the_clone_folder(self):
        # A job that prepares nothing passes the folder check and changes nothing.
        with tempfile.TemporaryDirectory() as directory:
            copy = Path(directory) / CLONE / "scripts/ci" / "prepare-job.sh"
            copy.parent.mkdir(parents=True)
            copy.write_text(ci_map.PREPARE.read_text())
            result = subprocess.run(["bash", str(copy), "framework-tooling"], capture_output=True, text=True)
            self.assertEqual(0, result.returncode, result.stderr)


class InstallSdkTest(unittest.TestCase):
    SCRIPT = REPO / "scripts/ci/install-sdk.sh"

    def run_script(self, env, *arguments):
        return subprocess.run(["bash", str(self.SCRIPT), *arguments], capture_output=True, text=True,
                              env={"PATH": os.environ["PATH"], **env})

    def test_an_sdk_that_is_there_is_not_installed_again(self):
        with tempfile.TemporaryDirectory() as directory:
            sdk = Path(directory) / "sdk" / "zephyr-sdk-1.0.1"
            sdk.mkdir(parents=True)
            result = self.run_script({"SDK_VERSION": "1.0.1", "ZEPHYR_SDK_INSTALL_DIR": str(sdk)}, directory)
            self.assertEqual(0, result.returncode, result.stderr)

    def test_a_missing_sdk_is_installed_with_west_into_the_parent_folder(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            (base / "bin").mkdir()
            (base / "zephyr").mkdir()
            west = base / "bin" / "west"
            west.write_text('#!/usr/bin/env bash\necho "$PWD $*" > "$WEST_LOG"\n')
            west.chmod(0o755)
            sdk = base / "sdk" / "zephyr-sdk-1.0.1"
            env = {"SDK_VERSION": "1.0.1", "ZEPHYR_SDK_INSTALL_DIR": str(sdk), "WEST_LOG": str(base / "log"),
                   "PATH": f"{base / 'bin'}:{os.environ['PATH']}", "GH_TOKEN": "token-value"}
            result = self.run_script(env, str(base / "zephyr"))
            self.assertEqual(0, result.returncode, result.stderr)
            log = (base / "log").read_text()
            self.assertIn("sdk install --version 1.0.1", log)
            self.assertIn(f"--install-base {base / 'sdk'}", log)
            self.assertIn("--gnu-toolchains arm-zephyr-eabi", log)
            self.assertIn("--personal-access-token token-value", log)
            self.assertTrue(log.startswith(str((base / "zephyr").resolve())) or log.startswith(str(base / "zephyr")))

    def test_missing_settings_are_errors(self):
        self.assertNotEqual(0, self.run_script({}, "zephyr").returncode)


@ci_map.needs_tomllib
class JenkinsTest(unittest.TestCase):
    """The root Jenkinsfile runs the framework jobs, through the same scripts, as the GitHub workflow."""

    @classmethod
    def setUpClass(cls):
        cls.jenkinsfile = (REPO / "Jenkinsfile").read_text()
        cls.run_job = (REPO / "scripts/ci/jenkins/run-job.sh").read_text()
        cls.jobs = list(ci_map.data()["jobs"])

    def stages(self):
        return re.findall(r"stage\('(framework-[\w-]+)'\) \{\n\s+(agent .*)\n\s+steps \{ script \{ "
                          r"(run(?:Agent)?Job)\('([\w-]+)'\) \} \}", self.jenkinsfile)

    def test_every_job_has_a_stage_that_runs_it(self):
        self.assertEqual(sorted(self.jobs), sorted(stage for stage, _, _, job in self.stages() if stage == job))
        self.assertEqual(len(self.jobs), len(self.stages()))

    def test_the_stages_call_only_the_repository_scripts(self):
        self.assertEqual(["scripts/ci/jenkins/run-job.sh ${job}", "scripts/ci/${suites}.sh"],
                         re.findall(r"\bsh \"([^\"]+)\"", self.jenkinsfile))
        self.assertIn('scripts/ci/prepare-job.sh "$job"', self.run_job)
        self.assertIn('exec scripts/ci/run-tier.sh "$tier" --job "$job"', self.run_job)

    def test_every_container_stage_runs_in_the_ci_image_without_j_link(self):
        # runJob runs a job in the CI image of scripts/ci/jenkins/ci-image.sh: the ci stage of Crux's
        # Dockerfile without the J-Link software. The Dev container job builds its image itself, so it
        # runs on an agent with Docker.
        image = (REPO / "scripts/ci/jenkins/ci-image.sh").read_text()
        self.assertIn("build_args=(--build-arg CRUX_JLINK=0 --target ci -f .devcontainer/Dockerfile)", image)
        for stage, agent, runner, _ in self.stages():
            with self.subTest(stage=stage):
                if stage == "framework-devcontainer":
                    self.assertEqual("runAgentJob", runner)
                    self.assertIn("label 'docker'", agent)
                else:
                    self.assertEqual("runJob", runner)
                    self.assertIn("label ''", agent)

    def test_the_dev_container_stage_leaves_files_that_the_agent_can_delete(self):
        # runAgentJob removes the stage folder as the agent user; the containers run as root, so
        # scripts/ci/jenkins/run-job.sh gives the files back after the job's last check
        # (test_one_container.JenkinsDevcontainerJob runs it).
        self.assertIn("runAgentJob('framework-devcontainer')", self.jenkinsfile)
        self.assertIn('--entrypoint chown crux-dev -R "$(id -u):$(id -g)" /workspace', self.run_job)

    def test_every_stage_checks_the_repository_out_as_crux(self):
        # west-framework.yml (self: path crux), prepare-job.sh (west init -l ... crux) and
        # scripts/bootstrap-zephyr.sh, which the Dev container job runs, all expect the folder name crux.
        for stage, agent, _, _ in self.stages():
            with self.subTest(stage=stage):
                self.assertIn(f'customWorkspace "crux-ci/${{env.BUILD_TAG}}/{stage}/crux"', agent)

    def test_the_jenkins_tools_and_pins_come_from_the_repository_files(self):
        self.assertIn("scripts/ci/requirements-tools.txt", self.run_job)
        self.assertNotIn("include-check-pins.json", self.run_job)

    @ci_map.needs_workflows
    def test_the_sdk_version_is_the_one_of_the_workflow_and_the_image(self):
        version = re.search(r"SDK_VERSION = '([\d.]+)'", self.jenkinsfile).group(1)
        self.assertIn(f"ZEPHYR_SDK_INSTALL_DIR = '/opt/crux-cache/sdk/zephyr-sdk-{version}'", self.jenkinsfile)
        self.assertIn(f"/opt/crux-cache/sdk/zephyr-sdk-{version}", (REPO / ".devcontainer/devcontainer.json").read_text())
        self.assertIn(f"/opt/crux-cache/sdk/zephyr-sdk-{version}", (REPO / "scripts/ci/devcontainer-exec.sh").read_text())
        for job in workflow("framework.yml")["jobs"].values():
            if "SDK_VERSION" in job.get("env", {}):
                self.assertEqual(version, job["env"]["SDK_VERSION"])

    def test_the_jenkins_file_archives_only_the_check_reports_and_the_sboms(self):
        # Hashes only: no image, ELF or map file leaves a build (CONTRIBUTING, Content rules).
        # archiveArtifacts takes comma-separated Ant patterns, so each pattern is compared.
        archived = {
            pattern
            for patterns in re.findall(r"archiveArtifacts [^\n]*artifacts: '([^']+)'", self.jenkinsfile)
            for pattern in patterns.split(",")
        }
        self.assertEqual(
            {
                "build/ci/**",
                "build/ci/ci-image.txt",
                "build/base/spdx/**",
                "build/zephyr/core-product/spdx/**",
                "build/zephyr/core-product/spdx3/**",
                "web/crux-web.cdx.json",
            },
            archived,
        )

    def test_no_github_workflow_runs_the_jenkins_files(self):
        for path in WORKFLOWS.glob("*.yml"):
            with self.subTest(workflow=path.name):
                self.assertNotIn("Jenkinsfile", path.read_text())
                self.assertNotIn("scripts/ci/jenkins", path.read_text())


class TierSectionReferences(unittest.TestCase):
    """docs/ci.md describes the tiers of every job, the framework jobs included; the framework guide
    keeps a short CI tiers section that points there, and Crux's CONTRIBUTING.md has none."""

    def test_every_pointer_to_the_ci_tiers_names_the_ci_page(self):
        root = Path(__file__).resolve().parents[3]
        guide = (root / "docs" / "framework" / "contributing.md").read_text()
        self.assertRegex(guide, r"(?m)^#+ CI tiers$")
        self.assertIn("(../ci.md#framework-jobs)", guide)
        self.assertNotRegex((root / "CONTRIBUTING.md").read_text(), r"(?m)^#+ CI tiers$")
        names = subprocess.run(
            ["git", "-C", str(root), "grep", "-l", "-E",
             r"CONTRIBUTING\.md(#ci-tiers|, CI tiers| \(section .CI tiers)|contributing\.md#ci-tiers", "--",
             ".", ":!docs/framework/changelog.md", ":!docs/evidence", ":!tests/framework/tooling/test_ci_tiers.py"],
            capture_output=True, text=True).stdout.split()
        self.assertEqual([], names)


if __name__ == "__main__":
    unittest.main()
