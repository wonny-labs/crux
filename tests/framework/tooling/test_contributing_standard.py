# SPDX-License-Identifier: Apache-2.0
"""Checks that CONTRIBUTING.md states the coding and analysis position of the repository: the prefix
of the product's Kconfig symbols, and the section on static analysis and the coding standard with
the facts that were measured on main at merge e11e971.

The numbers in the section are pinned against the repository itself, so they cannot drift without a
failing test: the host-built sources are read from tests/framework/host/CMakeLists.txt and the tracked sources
come from git."""

import pathlib
import re
import subprocess
import sys
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "scripts" / "framework"))

import analyze_host  # noqa: E402
import check_spdx  # noqa: E402
import ci_map  # noqa: E402

PLATFORM_GUIDELINES = (
    "https://github.com/wonny-labs/crux/blob/"
    "751e04aead779ac08e438ec1e2640e57fc50e9fe/docs/coding-guidelines.md"
)
HEADING = "## Static analysis and coding standard"


def contributing():
    return (ROOT / "docs" / "framework" / "contributing.md").read_text()


def section():
    body = contributing()
    start = body.index(HEADING)
    match = re.search(r"^## ", body[start + len(HEADING):], re.MULTILINE)
    end = start + len(HEADING) + match.start() if match else len(body)
    return body[start:end]


def flat(text):
    return " ".join(text.split())


def without_cmake_comments(text):
    """The CMake text without its comment lines: a comment may name a file that is not a source."""
    return "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("#"))


def host_built_sources():
    """The sources of this repository that tests/framework/host builds, read from its CMake files."""
    sources = set()
    host = without_cmake_comments((ROOT / "tests/framework/host/CMakeLists.txt").read_text())
    for name in re.findall(r"(?<![\w./-])([\w./-]+\.c)\b", host):
        sources.add((ROOT / "tests/framework/host" / name).resolve())
    return sources


def tracked_c_sources():
    """The sources that scripts/framework/analyze_host.py lists: tracked, or new and not ignored."""
    return {path.resolve() for path in analyze_host.tracked_sources(ROOT)}


def not_analysed():
    return sorted(tracked_c_sources() - host_built_sources())


def statements(text, command):
    """The argument text of each `command(...)` call of a CMake file."""
    return re.findall(rf"^\s*{command}\((.*?)\)", text, re.MULTILINE | re.DOTALL)


def c_names(text):
    return {pathlib.PurePosixPath(n).name for n in re.findall(r"[\w./${}-]+\.c\b", text)}


def product_sources_with_warning_flags():
    """Basenames of the sources that the application's CMake files build with -Wall -Wextra -Werror."""
    flags = "-Wall -Wextra -Werror"
    flagged = set()
    app = (ROOT / "tests/framework/fixture/image/CMakeLists.txt").read_text()
    if f"target_compile_options(app PRIVATE {flags})" in app:
        for args in statements(app, "target_sources"):
            if args.startswith("app "):
                flagged |= c_names(args)
    # The framework library of the module, for the base image.
    module = (ROOT / "framework/CMakeLists.txt").read_text()
    if f"zephyr_library_compile_options({flags})" in module:
        for args in statements(module, "zephyr_library_sources"):
            flagged |= c_names(args)
        # The record of the framework's commands, which the zone's file adds to the same library.
        for args in statements((ROOT / "framework/compose/CMakeLists.txt").read_text(), "target_sources"):
            if args.startswith("crux_framework "):
                flagged |= c_names(args)
    # The starter image, which a product copies.
    template = (ROOT / "templates/product/app/CMakeLists.txt").read_text()
    if f"target_compile_options(app PRIVATE {flags})" in template:
        for args in statements(template, "target_sources"):
            if args.startswith("app "):
                flagged |= c_names(args)
    compose = (ROOT / "framework/compose/CMakeLists.txt").read_text()
    if f"target_compile_options(crux_framework_compose PRIVATE {flags})" in compose:
        for command in ("add_library", "target_sources"):
            for args in statements(compose, command):
                if args.startswith("crux_framework_compose "):
                    flagged |= c_names(args)
    return flagged


def scenario_cmake_files():
    return sorted([*(ROOT / "tests").glob("framework/*/CMakeLists.txt"),
                   ROOT / "tests" / "framework" / "product_integration" / "CMakeLists.txt"])


def sources_given_compile_options_by_scenarios():
    names = set()
    for path in scenario_cmake_files():
        for args in statements(path.read_text(), "set_source_files_properties"):
            if "COMPILE_OPTIONS" in args:
                names |= c_names(args)
    return names


class ProductKconfigPrefix(unittest.TestCase):
    def test_the_prefix_is_recorded_as_the_products_own(self):
        body = flat(contributing())
        self.assertIn("`CRUX_FRAMEWORK_`", body)
        self.assertRegex(body, r"not Crux platform symbols")

    def test_the_platform_sample_and_the_refusal_are_stated_with_their_reason(self):
        body = flat(section())
        self.assertIn("`CONFIG_CRUX_INTEGRATION_PROBE`", body)
        self.assertIn("refuses", body)
        self.assertIn("as a further owner of the native watchdog", body)
        # The probe's symbol no longer shares a prefix with this repository's former Kconfig prefix.
        self.assertNotIn("former Kconfig prefix", body)
        self.assertNotIn("not because of the prefix", body)
        self.assertIn("`tests/board_images/integration_probe/Kconfig`", body)
        # Approved change (one documentation set): the finding note is deleted, so the
        # statement is checked against the source it cites instead of the note.
        self.assertIn("`components/system/ports/zephyr/CMakeLists.txt`", body)
        self.assertNotIn("at the pinned commit", body)
        self.assertNotRegex(body, r"same prefix, so")
        refusal = (ROOT / "components/system/ports/zephyr/CMakeLists.txt").read_text()
        for symbol in ("CRUX_INTEGRATION_PROBE", "WDT_SHELL", "HWINFO_SHELL", "TASK_WDT_HW_FALLBACK"):
            self.assertIn(symbol, refusal)
            self.assertIn(symbol, body.replace("CONFIG_", "") if symbol != "CRUX_INTEGRATION_PROBE" else body)

    def test_the_product_defines_no_symbol_of_the_sample(self):
        self.assertNotIn("config CRUX_INTEGRATION_PROBE", (ROOT / "tests/framework/fixture/image/Kconfig").read_text())

    def test_every_product_symbol_has_the_prefix(self):
        for line in (ROOT / "tests/framework/fixture/image/Kconfig").read_text().splitlines():
            match = re.match(r"\s*(?:menu)?config (\w+)", line)
            if match:
                self.assertTrue(match.group(1).startswith("CRUX_FRAMEWORK_"), line)


class StaticAnalysisSection(unittest.TestCase):
    def test_the_section_exists_once(self):
        self.assertEqual(1, contributing().count(HEADING))

    def test_the_section_is_short(self):
        self.assertLessEqual(len(section().splitlines()), 45)

    def test_the_section_names_the_scripts_as_the_source_of_truth(self):
        body = flat(section())
        self.assertIn("The scripts and workflows named here are the source of truth", body)
        self.assertNotIn("18 November 2026", body)

    def test_format_gate(self):
        body = flat(section())
        self.assertIn("clang-format 18.1.8", body)
        self.assertIn("every tracked C file", body)
        self.assertIn("`scripts/check-format.sh`", body)

    def test_tidy_scope_and_the_not_analysed_list_match_the_repository(self):
        body = flat(section())
        analysed = host_built_sources()
        missing = set(not_analysed())
        # The factory reset's root_clear.c and its host test added two.
        # The network settings of the framework, their host test and Crux's address rules added three.
        # supervision_start.c, which a host test builds now, and that test added two.
        # configuration_close.c, its test, the three Crux sources that the test builds and the fake lock
        # added six.
        # factory_reset.c, its test, the fakes that two tests share and Crux's reboot.c added four;
        # time_types.c, for the total of the waits of configuration_close.c, added one.
        # ssh_start.c, which a host test builds now, file_area_start.c and that test added three.
        # update_start.c and its test, the interlock test and the eleven sources of Crux's image state
        # and update agent and two of their Host fakes that it builds added sixteen.
        # storage_mount.c, which a host test builds now, and that test added two.
        # update_trial.c and its test added two.
        # log_file_start.c, log_file_commands.c, their tests and that of the log files' directory added five.
        # fatal_zephyr.c, which a host test builds now, that test and test_recovery_early.c added three.
        # retained_zephyr.c, which a host test builds now, and that test added two.
        # app_restart.c and its test added two.
        # network_second_start.c and its test added two.
        # service_alarm.c, its test, time_sync.c, which a host test builds now, and that test added four.
        # crash_record.c, crash_zephyr.c, a test of each and the fuzz target added five.
        # crash_area_zephyr.c, crash_store.c, crash_commands.c, the tests of the last two, and the File
        # fake and Crux's file.c, which the first of them builds, added seven.
        # alarm_reset.c and its test added two.
        # The five portable sources of the reset record and the reset input, with a test of each, added ten.
        # product_roles.c and its test added two.
        self.assertEqual(118, len(analysed))
        # access_start.c, the scenarios serial_only and identity_required and their variants
        # status_refused, store_unusable and certificate_unread added six; ssh_start.c and the
        # source of the scenario ssh added two.
        # supervision_start.c left the list when a host test built it, and the source of the scenario
        # network_settings joined it. ssh_start.c left it when a host test built it, and the
        # source of the scenario serial_only.file_area joined it. storage_mount.c left it when a
        # host test built it, and the three sources of the scenario persistent_volume joined it.
        # The scenario update, its product part and its refused call added three.
        # log_file_record.c, the scenario log_file and the log cases of persistent_volume added three.
        # fatal_zephyr.c left it when a host test built it, and the source of the scenario
        # fatal_reset joined it. retained_zephyr.c left it when a host test built it.
        # time_sync.c left it when a host test built it.
        # The scenario network_flood and its Ethernet driver added two.
        # crash_commands_record.c and the scenario crash_files added two.
        # The scenario network_dhcp added one, its server and the scenario without storage one each.
        # The scenario network_second added one.
        # The scenario alarm_reset added one.
        # The scenario factory_reset_boot_data added one.
        # reset_zephyr.c and the two sources of the scenario reset_input added three.
        # The role of the scenarios and the eight sources of the scenario roles added nine.
        self.assertEqual(73, len(missing))
        self.assertIn("clang-tidy 18", body)
        for family in ("bugprone", "clang-analyzer", "performance", "portability"):
            self.assertIn(f"`{family}`", body)
        self.assertIn("warnings are errors", body)
        self.assertIn("the 118 sources", body)
        self.assertIn("`scripts/framework/analyze_host.py`", body)
        self.assertIn("did not analyse, 73:", body)
        self.assertIn("of the 73 sources above", body)
        # Criterion 41, delivery stage 3: the Zephyr sources from the native_sim compile database.
        self.assertIn("`scripts/framework/analyze_zephyr.py`", body)
        self.assertIn("`static-analysis-zephyr`", body)
        self.assertIn("the sources that the host tests do not build", body)
        self.assertIn("Zephyr or Crux headers or Kconfig values", body)
        self.assertNotIn("because they need Zephyr headers", body)
        self.assertIn("without failing", body)

    def test_the_product_sources_get_warning_flags_and_the_scenario_sources_do_not(self):
        body = flat(section())
        # By path: the template's main() and the base image's main() share the basename main.c.
        paths = [path.relative_to(ROOT).as_posix() for path in not_analysed()]
        self.assertEqual(73, len(paths))
        flagged = product_sources_with_warning_flags()
        # The base image, in the fixture folder, and the starter image are product sources.
        fixtures = ("tests/framework/fixture/image/", "templates/product/app/")
        scenario_paths = {p for p in paths if p.startswith("tests/") and not p.startswith(fixtures)}
        scenario = {pathlib.PurePosixPath(p).name for p in scenario_paths}
        product = {pathlib.PurePosixPath(p).name for p in set(paths) - scenario_paths}
        self.assertEqual(56, len(scenario_paths))
        self.assertEqual(56, len(scenario), "a basename of a scenario source is not unique")
        self.assertEqual(17, len(set(paths) - scenario_paths))
        # Each product source is built with the flags by the CMake files that name them.
        self.assertEqual(product, product & flagged, sorted(product - flagged))
        # No scenario source is in a COMPILE_OPTIONS list, and no scenario file sets the flags on
        # a target: they are set only on the product sources that a scenario pulls in.
        given = sources_given_compile_options_by_scenarios()
        for name in scenario:
            self.assertNotIn(name, given)
            self.assertNotIn(name, flagged)
        for path in scenario_cmake_files():
            self.assertNotRegex(path.read_text(), r"target_compile_options\(app", path.name)
        # The text says exactly that.
        self.assertIn("17 of those 73 are product sources", body)
        self.assertIn("`-Wall -Wextra -Werror`", body)
        self.assertIn("The other 56 are the `native_sim` scenario sources", body)
        self.assertIn("not on the scenario source", body)
        self.assertNotIn("Those 16 sources get compiler warnings only", body)
        self.assertNotRegex(body, r"(?i)twister")

    def test_identifier_naming_is_listed_without_options(self):
        body = flat(section())
        tidy = (ROOT / ".clang-tidy").read_text()
        self.assertRegex(tidy, r"(?m)^\s*readability-identifier-naming\s*$")
        self.assertNotIn("CheckOptions", tidy)
        self.assertIn("`readability-identifier-naming` without options", body)
        self.assertIn("checks no naming rule", body)

    def test_the_spdx_allowlist_has_the_length_the_text_gives(self):
        self.assertEqual(1, len(check_spdx.ALLOWLIST))
        self.assertIn("a list of one older script", flat(section()))

    def test_other_checks_are_named_with_where_they_run(self):
        body = flat(section())
        self.assertIn("`scripts/framework/check_boundary.py`", body)
        self.assertIn("`Boundary check`", body)
        self.assertIn("`.github/workflows/framework.yml`", body)
        self.assertIn("`Static analysis`", body)

    # Approved behaviour change (criterion 41, delivery stage 2): the host-test coverage is reported by
    # gcovr. Approved behaviour change (criterion 41, Framework MVP part,
    # 2026-11-28): the check gates at a threshold, which tests/framework/tooling/test_host_coverage_gate.py holds,
    # and the text says so. Approved change (2026-11-30): the check native-sim-coverage reports the
    # native_sim line coverage without a threshold, and the text says so. The other tools stay out.
    def test_what_is_not_measured_or_linted_is_stated_and_true(self):
        body = flat(section())
        self.assertNotIn("no coverage measurement of the `native_sim` scenarios", body)
        self.assertNotIn("nothing measures how much of the code", body)
        self.assertNotIn("no coverage threshold", body)
        native = ci_map.run("native-sim-coverage")
        self.assertIn("--coverage", native)
        self.assertIn("report only, no threshold", native)
        self.assertIn("GITHUB_STEP_SUMMARY", native)
        self.assertNotIn("--fail-under", native)
        self.assertIn("`native-sim-coverage`", body)
        self.assertIn("reports the line coverage of the `native_sim` scenarios", body)
        self.assertIn("in the job summary, without a threshold", body)
        self.assertIn("low coverage never fails the check; a failing run does", body)
        row = next(
            line for line in (ROOT / "docs" / "framework" / "contributing.md").read_text().splitlines()
            if line.startswith("| `framework-tooling`")
        )
        self.assertIn("`native-sim-coverage`", row)
        self.assertIn("Python, shell, YAML and CMake", body)
        workflows = " ".join(
            p.read_text().lower() for p in (ROOT / ".github/workflows").glob("*.yml")
        )
        # The checks of the workflows are in the CI map file and the scripts of scripts/ci.
        workflows += " ".join(p.read_text().lower() for p in ci_map.ci_sources())
        for tool in ("lcov", "ruff", "flake8", "pylint", "shellcheck", "yamllint"):
            self.assertNotIn(tool, workflows)
        # Approved change (2026-12-02, one coverage gate, ADR-0009 T12): the check coverage-host-gate
        # replaced host-coverage and gates Core and the framework at one threshold.
        self.assertIn('id = "coverage-host-gate"', ci_map.MAP.read_text())
        coverage = (ROOT / "scripts" / "coverage-host.sh").read_text()
        self.assertIn("-DCRUX_HOST_COVERAGE=ON", coverage)
        self.assertIn("--fail-under-line", coverage)
        self.assertIn("`coverage-host-gate`", body)
        self.assertIn("--fail-under-line", body)
        self.assertNotIn("does not gate", body)

    def test_compliance_statement_is_negative_and_links_the_platform_text(self):
        body = flat(section())
        self.assertIn(
            "not a claim of MISRA C, CERT C, security or functional-safety compliance", body
        )
        self.assertIn(PLATFORM_GUIDELINES, section())
        self.assertNotRegex(body.lower(), r"advisory subset")

    def test_gaps_are_labelled_and_no_future_work_is_promised(self):
        body = flat(section())
        self.assertIn("known gaps, not scheduled", body.lower())
        self.assertNotRegex(body.lower(), r"\b(will be|we will|planned|roadmap|soon|later)\b")


def ci_row():
    for line in contributing().splitlines():
        if line.startswith("| `framework-tooling`, "):
            return flat(line)
    raise AssertionError("the framework-tooling row of the CI job table is missing")


@ci_map.needs_workflows
class CiJobTable(unittest.TestCase):
    def setUp(self):
        workflow = yaml.safe_load((ROOT / ".github/workflows/framework.yml").read_text())
        # The jobs of the first row; the Budget, Dev container, rebuild and release jobs have rows of their own.
        self.jobs = {job_id: job for job_id, job in workflow["jobs"].items()
                     if job_id not in ("budget", "devcontainer", "rebuild", "release")}

    def test_the_row_names_every_job_of_ci_yml(self):
        row = ci_row()
        for job_id, job in self.jobs.items():
            # The row shortens a name to its first words: "workload (native_sim and ...)" is `workload`.
            short = job["name"].split(" (")[0]
            self.assertIn(f"`{short}`", row, job_id)

    def test_the_patch_style_job_and_its_rule_are_in_the_row(self):
        row = ci_row()
        self.assertIn("`Patch style`", row)
        self.assertIn("checkpatch", row)
        self.assertIn("BRACES", row)
        self.assertIn("`scripts/check-patch.sh`", row)

    @ci_map.needs_tomllib
    def test_the_spdx_step_is_in_the_tooling_job(self):
        self.assertIn("spdx", ci_map.ids("framework-tooling"))
        self.assertEqual("python scripts/framework/check_spdx.py\n", ci_map.run("spdx"))
        row = ci_row()
        self.assertIn("`spdx`", row)
        self.assertIn("`scripts/framework/check_spdx.py`", row)

    @ci_map.needs_tomllib
    def test_the_kit_step_is_in_the_boundary_job(self):
        self.assertIn("kit-include-check", ci_map.ids("framework-boundary"))
        row = ci_row()
        self.assertIn("style kit as a further check", row)
        self.assertNotIn("one more step", row)


class SpdxAndPatchStyleFacts(unittest.TestCase):
    def test_the_section_states_the_spdx_check_as_the_script_defines_it(self):
        body = flat(section())
        self.assertIn("`scripts/framework/check_spdx.py`", body)
        self.assertIn("first-party C, CMake, Kconfig, Python and shell files", body)
        script = (ROOT / "scripts/framework/check_spdx.py").read_text()
        for suffix in ('".c"', '".h"', '".py"', '".sh"', '".cmake"', '"CMakeLists.txt"', '"Kconfig"'):
            self.assertIn(suffix, script)

    def test_the_section_states_the_checkpatch_gate_as_the_script_defines_it(self):
        body = flat(section())
        self.assertIn("`scripts/check-patch.sh`", body)
        self.assertIn("BRACES", body)
        self.assertIn("changed C lines", body)
        script = (ROOT / "scripts/check-patch.sh").read_text()
        self.assertIn('types="${CHECKPATCH_TYPES:-BRACES}"', script)
        self.assertIn("'*.c' '*.h'", script)
        # The Patch style job runs scripts/ci/check-patch-range.sh, which runs the script.
        self.assertIn("scripts/ci/check-patch-range.sh", (ROOT / "scripts/ci/checks.toml").read_text())
        self.assertIn('exec scripts/check-patch.sh "$base" HEAD',
                      (ROOT / "scripts/ci/check-patch-range.sh").read_text())

    def test_the_not_done_line_still_holds_for_python_shell_yaml_and_cmake(self):
        # Header and brace checks are not linting of the languages: no linter is configured.
        self.assertIn("no linting of Python, shell, YAML and CMake", flat(section()))


class ContentRules(unittest.TestCase):
    """The section that says what may not be added is called "Content rules", keeps the employer
    and private-repository items of the public repository, and docs/framework/reviewing.md points at it.
    Approved change (one documentation set): the section moved to the one rulebook,
    the repository's CONTRIBUTING.md."""

    HEADING = "## Content rules"

    @staticmethod
    def rulebook():
        return (ROOT / "CONTRIBUTING.md").read_text()

    def body(self):
        text = self.rulebook()
        start = text.index(self.HEADING)
        match = re.search(r"^## ", text[start + len(self.HEADING):], re.MULTILINE)
        end = start + len(self.HEADING) + match.start() if match else len(text)
        return flat(text[start:end])

    def test_the_section_exists_once_under_its_new_name(self):
        self.assertEqual(1, self.rulebook().count(self.HEADING + "\n"))
        self.assertNotIn("## A public repository", self.rulebook())
        self.assertNotIn(self.HEADING + "\n", contributing())

    def test_the_section_keeps_every_rule(self):
        body = self.body()
        for needle in ("Everything in this repository is public.", "a name of an employer or customer",
                       "a proprietary product or runtime", "a private repository",
                       "a reference to a private planning document", "tests/framework/tooling/test_public_text.py",
                       "the memory sizes of a real product", "secrets, keys or credentials",
                       "an absolute path of a personal or build machine", "Apache-2.0",
                       "no firmware image, `.elf` or `.map` file"):
            self.assertIn(needle, body, needle)

    def test_the_review_checklist_points_at_the_section(self):
        reviewing = (ROOT / "docs" / "framework" / "reviewing.md").read_text()
        self.assertIn('"Content rules"', reviewing)
        self.assertNotIn('"A public repository"', reviewing)


class CmakeCommentHelper(unittest.TestCase):
    def test_a_comment_that_names_a_c_file_is_not_a_source(self):
        text = "# net_client.c is built unchanged.\nadd_executable(t t.c)  # not a comment line\n"
        kept = without_cmake_comments(text)
        self.assertNotIn("net_client.c", kept)
        self.assertIn("add_executable(t t.c)", kept)


if __name__ == "__main__":
    unittest.main()

