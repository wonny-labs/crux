# SPDX-License-Identifier: Apache-2.0
"""Checks of the option A west manifest (Stage 1, Task 1) and of its Mbed-only import."""

import copy
import pathlib
import re
import subprocess
import sys
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import check_mbed_only  # noqa: E402
import ci_map  # noqa: E402


WORKSPACE = ROOT / "scripts" / "framework" / "ci" / "west-framework.yml"


def load_manifest():
    """The manifest of the framework's CI workspace (ADR-0032: the framework pins no Crux commit)."""
    return yaml.safe_load(WORKSPACE.read_text())["manifest"]


def crux_manifest():
    return yaml.safe_load((ROOT / "west.yml").read_text())["manifest"]


class WorkspaceManifest(unittest.TestCase):
    def test_it_imports_crux_s_own_manifest_without_the_wolf_projects(self):
        imported = load_manifest()["self"]["import"]
        self.assertEqual("west.yml", imported["file"])
        # The three GPL stacks are blocked by name, so enabling the Mbed TLS group activates Mbed
        # TLS and TF-PSA-Crypto and none of them; picolibc is blocked here and listed again below.
        self.assertEqual(["wolfssl", "wolfssh", "wolfpsa", "picolibc"], imported["name-blocklist"])

    def test_the_one_project_is_the_test_only_libc_at_crux_s_revision(self):
        projects = load_manifest()["projects"]
        self.assertEqual(["picolibc"], [p["name"] for p in projects])
        picolibc = projects[0]
        self.assertNotIn("import", picolibc)
        self.assertNotIn("groups", picolibc)
        self.assertEqual("zephyrproject-rtos", picolibc["remote"])
        self.assertEqual("modules/lib/picolibc", picolibc["path"])
        # The revision in Zephyr's own manifest at the Zephyr release that Crux pins, and Crux's.
        self.assertEqual("01254932e8e81085817ed61fd858648584ffe37c", picolibc["revision"])
        crux = next(p for p in crux_manifest()["projects"] if p["name"] == "picolibc")
        self.assertEqual(crux["revision"], picolibc["revision"])
        self.assertRegex(picolibc["revision"], r"^[0-9a-f]{40}$")

    def test_crux_s_manifest_keeps_its_zephyr_and_crypto_revisions(self):
        projects = {p["name"]: p for p in crux_manifest()["projects"]}
        self.assertEqual("41d10b59730406bbab4ca9f1fbbe9e96aafb4966", projects["zephyr"]["revision"])
        for name in ("mbedtls", "tf-psa-crypto", "wolfssl", "wolfssh", "wolfpsa"):
            self.assertIn("crux-secure-management", projects[name]["groups"], name)

    def test_the_comment_names_every_optional_group_of_the_crux_manifest(self):
        text = WORKSPACE.read_text()
        self.assertIn("No optional group is enabled here", text)
        self.assertIn("crux-framework-test", text)
        for group in ("crux-secure-management", "crux-reliance", "crux-boot", "crux-rtt"):
            self.assertIn(group, (ROOT / "west.yml").read_text(), group)

    def test_no_optional_group_is_enabled(self):
        self.assertNotIn("group-filter", load_manifest())

    def test_self_path_is_the_repository_name(self):
        self.assertEqual("crux", load_manifest()["self"]["path"])


# Output of `west list --all -f '{name} {active}'` in a resolved workspace (west 1.4.0 prints
# `active` or `inactive`). The Crux
# manifest filters its optional groups out, so `all` lists their projects as inactive.
BASE = [
    ("manifest", True), ("crux", True), ("zephyr", True), ("cmsis", True),
    ("cmsis_6", True), ("hal_nxp", True), ("littlefs", True), ("fatfs", True),
    ("picolibc", True), ("reliance-edge", False), ("mcuboot", False), ("segger", False),
]
WOLF = ["wolfssl", "wolfssh", "wolfpsa"]


def listing(mbed_active, wolf_active=None):
    """A listing; wolf_active None means the wolf projects are not in the resolved manifest."""
    rows = list(BASE)
    rows += [("mbedtls", mbed_active), ("tf-psa-crypto", mbed_active)]
    if wolf_active is not None:
        rows += [(name, wolf_active) for name in WOLF]
    return "".join(f"{name} {'active' if active else 'inactive'}\n" for name, active in rows)


def run_check(mode, text):
    return subprocess.run(
        [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"), "--mode", mode],
        input=text, capture_output=True, text=True,
    )


class MbedOnlyManifest(unittest.TestCase):
    def test_the_real_manifest_passes_the_static_check(self):
        self.assertEqual([], check_mbed_only.check_manifest(load_manifest()))

    def test_a_manifest_without_the_blocklist_fails_the_static_check(self):
        manifest = copy.deepcopy(load_manifest())
        manifest["self"]["import"] = "west.yml"
        problems = check_mbed_only.check_manifest(manifest)
        self.assertTrue(problems)
        self.assertIn("not narrowed", problems[0])

    def test_a_blocklist_that_misses_one_wolf_project_fails_the_static_check(self):
        for missing in WOLF:
            manifest = copy.deepcopy(load_manifest())
            manifest["self"]["import"] = {
                "file": "west.yml", "name-blocklist": [name for name in WOLF if name != missing]
            }
            problems = check_mbed_only.check_manifest(manifest)
            self.assertEqual(1, len(problems), problems)
            self.assertIn(missing, problems[0])

    def test_an_import_that_only_filters_by_path_fails_the_static_check(self):
        manifest = copy.deepcopy(load_manifest())
        manifest["self"]["import"] = {"file": "west.yml", "path-blocklist": ["manifest"]}
        self.assertTrue(check_mbed_only.check_manifest(manifest))

    def test_an_allowlist_without_the_wolf_projects_passes_the_static_check(self):
        manifest = copy.deepcopy(load_manifest())
        manifest["self"]["import"] = {"file": "west.yml", "name-allowlist": ["zephyr", "mbedtls"]}
        self.assertEqual([], check_mbed_only.check_manifest(manifest))
        manifest["self"]["import"] = {"file": "west.yml", "name-allowlist": ["zephyr", "wolfssl"]}
        self.assertTrue(check_mbed_only.check_manifest(manifest))

    def test_an_enabled_optional_group_fails_the_static_check(self):
        for group in ("crux-secure-management", "crux-reliance", "crux-boot", "crux-rtt", "crux-framework-test"):
            manifest = copy.deepcopy(load_manifest())
            manifest["group-filter"] = [f"+{group}"]
            problems = check_mbed_only.check_manifest(manifest)
            self.assertTrue(problems, group)
            self.assertIn(group, problems[0])

    def test_a_manifest_without_crux_fails_the_static_check(self):
        manifest = copy.deepcopy(load_manifest())
        del manifest["self"]["import"]
        self.assertTrue(check_mbed_only.check_manifest(manifest))

    def test_a_product_manifest_that_imports_crux_as_a_project_is_checked_too(self):
        manifest = yaml.safe_load((ROOT / "tests" / "framework" / "fixture" / "product_template" / "west.yml").read_text())["manifest"]
        manifest.pop("group-filter")
        self.assertEqual([], check_mbed_only.check_manifest(manifest))
        manifest["projects"][0]["import"] = True
        self.assertTrue(check_mbed_only.check_manifest(manifest))


class CruxAsManifestRepository(unittest.TestCase):
    """In the framework's CI workspace Crux is the manifest repository, which west lists as
    `manifest`; a product workspace lists it as the project `crux`."""

    @staticmethod
    def framework_listing(mbed_active):
        return "".join(line for line in listing(mbed_active).splitlines(keepends=True)
                       if not line.startswith("crux "))

    def test_the_framework_workspace_passes_when_crux_is_the_manifest_repository(self):
        for mode, active in (("default", False), ("mbed", True)):
            result = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"), "--mode", mode,
                 "--crux-is-manifest"], input=self.framework_listing(active), capture_output=True, text=True)
            self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_without_the_option_a_listing_without_crux_still_fails(self):
        self.assertEqual(1, run_check("default", self.framework_listing(False)).returncode)

    def test_with_the_option_an_inactive_manifest_repository_fails(self):
        text = self.framework_listing(False).replace("manifest active", "manifest inactive")
        result = subprocess.run(
            [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"), "--mode", "default",
             "--crux-is-manifest"], input=text, capture_output=True, text=True)
        self.assertEqual(1, result.returncode)


class MbedOnlyListing(unittest.TestCase):
    def test_default_workspace_keeps_the_wolf_projects_out_and_the_mbed_pair_inactive(self):
        self.assertEqual([], check_mbed_only.check_listing(listing(False), "default"))

    def test_group_enabled_workspace_has_the_mbed_pair_active_and_no_wolf_project(self):
        self.assertEqual([], check_mbed_only.check_listing(listing(True), "mbed"))

    def test_negative_control_unnarrowed_manifest_with_the_group_on_fails(self):
        for mode in ("default", "mbed"):
            problems = check_mbed_only.check_listing(listing(True, wolf_active=True), mode)
            for name in WOLF:
                self.assertTrue(any(name in problem for problem in problems), (mode, name))

    def test_negative_control_unnarrowed_manifest_with_the_group_off_fails(self):
        # The wolf projects are inactive but listed: the next group change would activate them.
        problems = check_mbed_only.check_listing(listing(False, wolf_active=False), "default")
        self.assertEqual(3, len(problems), problems)

    def test_an_inactive_mbed_pair_fails_in_mbed_mode(self):
        problems = check_mbed_only.check_listing(listing(False), "mbed")
        self.assertEqual(2, len(problems), problems)

    def test_an_active_mbed_pair_fails_in_default_mode(self):
        problems = check_mbed_only.check_listing(listing(True), "default")
        self.assertEqual(2, len(problems), problems)

    def test_an_active_reliance_edge_fails_in_both_modes(self):
        for mode, mbed in (("default", False), ("mbed", True)):
            text = listing(mbed).replace("reliance-edge inactive", "reliance-edge active")
            problems = check_mbed_only.check_listing(text, mode)
            self.assertEqual(1, len(problems), (mode, problems))
            self.assertIn("reliance-edge", problems[0])

    def test_the_group_adds_exactly_the_mbed_pair_to_the_active_projects(self):
        self.assertEqual([], check_mbed_only.check_group_delta(listing(False), listing(True)))

    def test_a_project_that_crux_adds_to_the_group_fails_the_delta(self):
        # A new project in crux-secure-management would be active only with the group on.
        extra = listing(True) + "newstack active\n"
        problems = check_mbed_only.check_group_delta(listing(False), extra)
        self.assertEqual(1, len(problems), problems)
        self.assertIn("newstack", problems[0])
        # The single-listing check does not see it: the delta is what catches it.
        self.assertEqual([], check_mbed_only.check_listing(extra, "mbed"))

    def test_an_inactive_extra_project_does_not_fail_the_delta(self):
        extra = listing(True) + "newstack inactive\n"
        self.assertEqual([], check_mbed_only.check_group_delta(listing(False), extra))

    def test_a_missing_mbed_module_fails_the_delta(self):
        lacking = listing(True).replace("tf-psa-crypto active\n", "")
        problems = check_mbed_only.check_group_delta(listing(False), lacking)
        self.assertEqual(1, len(problems), problems)
        self.assertIn("tf-psa-crypto", problems[0])

    def test_a_group_that_changes_nothing_fails_the_delta(self):
        problems = check_mbed_only.check_group_delta(listing(True), listing(True))
        self.assertEqual(2, len(problems), problems)

    def test_command_line_baseline_adds_the_delta_check(self):
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            base = pathlib.Path(directory) / "default.txt"
            base.write_text(listing(False))
            ok = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"), "--mode", "mbed",
                 "--baseline", str(base)], input=listing(True), capture_output=True, text=True)
            self.assertEqual(0, ok.returncode, ok.stdout + ok.stderr)
            bad = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"), "--mode", "mbed",
                 "--baseline", str(base)], input=listing(True) + "newstack active\n",
                capture_output=True, text=True)
            self.assertEqual(1, bad.returncode)
            self.assertIn("newstack", bad.stdout)
            wrong_mode = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"), "--mode", "default",
                 "--baseline", str(base)], input=listing(False), capture_output=True, text=True)
            self.assertEqual(2, wrong_mode.returncode)

    def test_an_empty_or_unresolved_listing_does_not_pass(self):
        for text in ("", "manifest active\n", "manifest active\ncrux active\n"):
            for mode in ("default", "mbed"):
                self.assertTrue(check_mbed_only.check_listing(text, mode), (text, mode))

    def test_a_line_that_is_not_name_and_state_is_rejected(self):
        with self.assertRaises(ValueError):
            check_mbed_only.parse_listing("crux\n")
        with self.assertRaises(ValueError):
            check_mbed_only.parse_listing("crux maybe\n")
        # `west list` prints the word active or inactive, not a Python boolean.
        with self.assertRaises(ValueError):
            check_mbed_only.parse_listing("crux True\n")

    def test_an_unknown_mode_is_rejected(self):
        with self.assertRaises(ValueError):
            check_mbed_only.check_listing(listing(False), "wolf")

    def test_command_line_exit_codes(self):
        ok = run_check("mbed", listing(True))
        self.assertEqual(0, ok.returncode, ok.stderr)
        self.assertIn("Mbed-only check passed (mbed)", ok.stdout)
        bad = run_check("mbed", listing(True, wolf_active=True))
        self.assertEqual(1, bad.returncode)
        self.assertIn("wolfssl", bad.stdout + bad.stderr)
        garbled = run_check("mbed", "not a listing\n")
        self.assertEqual(2, garbled.returncode)

    def test_command_line_reads_a_listing_file(self):
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "list.txt"
            path.write_text(listing(False))
            result = subprocess.run(
                [sys.executable, str(ROOT / "scripts" / "framework" / "check_mbed_only.py"),
                 "--mode", "default", "--listing", str(path)],
                capture_output=True, text=True,
            )
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("Mbed-only check passed (default)", result.stdout)


@ci_map.needs_tomllib
class PinsJobChecksTheResolvedWorkspace(unittest.TestCase):
    """The West pins job fetches the workspace with scripts/framework/ci/prepare-job.sh, then runs the checks
    of the job pins of scripts/framework/ci/checks.toml in order; NAMES names each step's check."""

    NAMES = {
        "pins-contract": "Contract check",
        "pins-mbed-default": "Mbed-only check, default workspace",
        "pins-mbed-group-on": "Mbed-only check, group on",
        "pins-negative-unnarrowed-import": "Negative control, an unnarrowed import must fail",
        "pins-negative-pin-without-reason": "Negative control, a pin without a reason must fail",
    }

    @classmethod
    def setUpClass(cls):
        jobs = yaml.safe_load((ROOT / ".github" / "workflows" / "framework-ci.yml").read_text())["jobs"]
        names = [step.get("name", "") for step in jobs["pins"]["steps"]]
        assert names.index("Prepare the workspace") < names.index("Run the checks of this tier")
        fetch = "".join(line.strip() + "\n" for line in ci_map.prepare_branch("pins").splitlines() if line.strip())
        cls.steps = [{"name": "Fetch the workspace", "run": fetch}]
        cls.steps += [{"name": cls.NAMES[c["id"]], "run": c["run"]} for c in ci_map.checks("pins")]
        cls.names = [step.get("name", "") for step in cls.steps]

    def index(self, fragment):
        matches = [i for i, name in enumerate(self.names) if fragment in name]
        self.assertEqual(1, len(matches), f"{fragment!r}: {self.names}")
        return matches[0]

    def run_text(self, fragment):
        return self.steps[self.index(fragment)]["run"]

    def test_the_two_checks_and_the_negative_control_exist_after_the_fetch(self):
        fetch = self.index("Fetch the workspace")
        for fragment in ("Mbed-only check, default", "Mbed-only check, group on",
                         "Negative control, an unnarrowed import"):
            self.assertGreater(self.index(fragment), fetch, fragment)

    def test_they_run_before_the_existing_negative_control_edits_west_yml(self):
        existing = self.index("Negative control, a pin without a reason")
        for fragment in ("Mbed-only check, default", "Mbed-only check, group on",
                         "Negative control, an unnarrowed import"):
            self.assertLess(self.index(fragment), existing, fragment)

    def test_the_checks_read_the_resolved_workspace_with_west_list(self):
        for fragment, mode in (("Mbed-only check, default", "default"),
                               ("Mbed-only check, group on", "mbed")):
            text = self.run_text(fragment)
            self.assertIn("west list --all -f '{name} {active}'", text)
            # Crux is the manifest repository of the framework workspace, listed as `manifest`.
            self.assertIn(f"check_mbed_only.py --crux-is-manifest --mode {mode}", text)
        # The group-on check also compares with the default listing.
        self.assertIn("--baseline list-default.txt", self.run_text("Mbed-only check, group on"))
        self.assertNotIn("--baseline", self.run_text("Mbed-only check, default"))

    def test_the_group_is_enabled_only_in_the_runner_and_switched_off_again(self):
        for fragment in ("Mbed-only check, group on", "Negative control, an unnarrowed import"):
            text = self.run_text(fragment)
            self.assertIn("west config --local manifest.group-filter -- +crux-secure-management", text)
            self.assertIn("west config --local -d manifest.group-filter", text)
        self.assertNotIn("west config", self.run_text("Mbed-only check, default"))
        self.assertNotIn("west config", self.run_text("Fetch the workspace"))

    def test_the_negative_control_must_fail_with_a_problem_and_restores_west_yml(self):
        # The workspace manifest is scripts/framework/ci/west-framework.yml, which imports Crux's
        # west.yml; the control imports it without the name filter.
        text = self.run_text("Negative control, an unnarrowed import")
        self.assertIn('manifest["self"]["import"] = "west.yml"', text)
        self.assertIn("--mode mbed", text)
        self.assertIn('test "$status" -eq 1', text)
        self.assertIn("grep -q 'wolfssl'", text)
        self.assertIn("git -C crux checkout -- scripts/framework/ci/west-framework.yml", text)

    def test_the_fetch_step_is_unchanged_and_no_group_is_enabled_there(self):
        text = self.run_text("Fetch the workspace")
        self.assertEqual("west init -l --mf scripts/framework/ci/west-framework.yml crux\nwest update\n", text)


if __name__ == "__main__":
    unittest.main()
