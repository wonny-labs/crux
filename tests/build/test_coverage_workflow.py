"""Check the coverage workflow: one Host gate, an advisory native_sim report, nothing uploaded.

The workflow measures how much of the Core and framework sources the Host and `native_sim` tests
execute. `ci.yml` calls it: the Host job runs in the full tier, so every ready pull request
measures Host coverage, and the `native_sim` job runs in the nightly tier only (ADR-0009 T11).
The Host job's gate step, `scripts/coverage-host.sh gate`, is the one coverage threshold
(ADR-0009 T12); no other figure or report may gate a change, and nothing may leave the
repository. A failed coverage build, test or gate fails its job; a failed report step does not.
These rules read the workflow text and the scripts it runs. Only the standard library is used
because `host.yml` runs this directory without PyYAML.
"""
from pathlib import Path
import re
import subprocess
import unittest

REPO = Path(__file__).resolve().parents[2]
WORKFLOW = REPO / ".github/workflows/coverage.yml"
HOST = REPO / ".github/workflows/host.yml"
CI = REPO / ".github/workflows/ci.yml"
NO_GITHUB = "this copy has no .github/workflows; see docs/ci.md#copies-without-github"
SCRIPTS = [REPO / "scripts/coverage-host.sh", REPO / "scripts/coverage-native-sim.sh"]
JOBS = ("host", "native-sim")
# Only GitHub's own actions may run; nothing here can upload to another service.
ALLOWED_ACTION_OWNERS = {"actions"}
UPLOAD_WORDS = re.compile(
    r"codecov|coveralls|sonar|\b(?:curl|wget)\s+(?:-|https?:)|secrets\.",
    re.IGNORECASE,
)
GATE_WORDS = re.compile(r"fail[-_]under|fail[-_]below|--fail", re.IGNORECASE)
GATE_STEP = "scripts/coverage-host.sh gate"


def job_text(workflow, job):
    """Return the lines of one job, from its key to the next job or end of file."""
    lines = workflow.splitlines()
    start = lines.index(f"  {job}:")
    end = next((i for i in range(start + 1, len(lines)) if re.match(r"  \S", lines[i])), len(lines))
    return lines[start:end]


def steps(job_lines):
    """Split a job into steps: {'title', 'text'}, in workflow order."""
    result = []
    for line in job_lines:
        if line.startswith("      - "):
            result.append({"title": line[8:].strip(), "text": line + "\n"})
        elif result and line.startswith("      "):
            result[-1]["text"] += line + "\n"
    return result


def pinned_use(workflow, action):
    match = re.search(rf"uses: ({re.escape(action)}@\S+)", workflow)
    return match.group(1) if match else None


def trigger_block(workflow):
    """Return the lines of the top-level `on:` block."""
    lines = workflow.splitlines()
    start = lines.index("on:")
    end = next((i for i in range(start + 1, len(lines)) if re.match(r"\S", lines[i])), len(lines))
    return lines[start + 1:end]


@unittest.skipUnless(WORKFLOW.parent.is_dir(), NO_GITHUB)  # a missing coverage.yml fails
class CoverageWorkflowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.workflow = WORKFLOW.read_text()
        cls.triggers = trigger_block(cls.workflow)

    def test_ci_yml_calls_it_and_a_manual_run_measures_both(self):
        # ci.yml starts it for pull requests, merges and the nightly schedule, with the tier and
        # base of the run (test_ci_gate.py). Run alone by hand, it defaults to the nightly tier,
        # so that both jobs measure.
        events = [line.strip().rstrip(":") for line in self.triggers if re.match(r"  \S", line)]
        self.assertEqual({"workflow_call", "workflow_dispatch"}, set(events))
        self.assertIn("    uses: ./.github/workflows/coverage.yml\n", CI.read_text())
        dispatch = "\n".join(self.triggers)
        dispatch = dispatch[dispatch.index("  workflow_dispatch:"):]
        self.assertIn("        default: nightly", dispatch)
        self.assertNotRegex(self.workflow, r"github\.event_name")

    def test_the_tier_plan_gates_every_later_step(self):
        # The map file decides when each job measures: coverage-host in the full and nightly
        # tiers outside documentation-only changes, and in the fast tier for a change to the
        # framework's host-tested sources (ADR-0009 T12); coverage-native-sim in the nightly tier only
        # (tests/build/test_ci_tiers.py). A job with no check selected skips its steps after the
        # plan and succeeds, as the other called workflows do.
        for job, map_job in zip(JOBS, ("coverage-host", "coverage-native-sim")):
            job_steps = steps(job_text(self.workflow, job))
            plans = [i for i, s in enumerate(job_steps) if "id: plan" in s["text"]]
            with self.subTest(job=job):
                self.assertEqual([1], plans, "the plan follows the checkout")
                self.assertIn(f'scripts/ci/run-tier.sh "$TIER" --job {map_job} --count', job_steps[1]["text"])
                self.assertIn("fetch-depth: 0", job_steps[0]["text"], "the plan compares commits")
                for step in job_steps[2:]:
                    with self.subTest(step=step["title"]):
                        self.assertIn("steps.plan.outputs.checks != '0'", step["text"])
            with self.subTest(env=job):
                self.assertIn("      TIER: ${{ inputs.tier || 'auto' }}", "\n".join(job_text(self.workflow, job)))
        self.assertIn("\nenv:\n  CRUX_CI_BASE: ${{ inputs.base }}\n", self.workflow)

    def test_token_is_read_only(self):
        self.assertIn("\npermissions:\n  contents: read\n", self.workflow)
        self.assertNotRegex(self.workflow, r"(?m)^\s*[a-z-]+:\s*write\b")
        self.assertNotIn("persist-credentials: true", self.workflow)

    def test_nothing_leaves_the_repository(self):
        self.assertIsNone(UPLOAD_WORDS.search(self.workflow))
        for script in SCRIPTS:
            with self.subTest(script=script.name):
                self.assertIsNone(UPLOAD_WORDS.search(script.read_text()))

    def test_only_the_host_gate_step_has_a_threshold(self):
        self.assertIsNone(GATE_WORDS.search(self.workflow))
        self.assertIsNone(GATE_WORDS.search((REPO / "scripts/coverage-native-sim.sh").read_text()))
        self.assertNotIn(GATE_STEP, "\n".join(job_text(self.workflow, "native-sim")))
        gates = [s for s in steps(job_text(self.workflow, "host")) if GATE_STEP in s["text"]]
        self.assertEqual(1, len(gates))

    def test_the_host_gate_runs_after_the_report_and_fails_the_job(self):
        # It runs after a failed report step too: a missing report then fails the gate, so a
        # broken measurement never passes for a measured one.
        host = steps(job_text(self.workflow, "host"))
        report = next(i for i, s in enumerate(host) if "id: report" in s["text"])
        gate = next(i for i, s in enumerate(host) if GATE_STEP in s["text"])
        self.assertGreater(gate, report)
        self.assertNotIn("continue-on-error", host[gate]["text"])
        self.assertIn("if: ${{ !cancelled() && steps.plan.outputs.checks != '0' }}", host[gate]["text"])
        self.assertIn('>> "$GITHUB_STEP_SUMMARY"', host[gate]["text"])

    def test_only_github_actions_run_and_pins_match_the_other_workflows(self):
        uses = re.findall(r"uses: ([^@\s]+)@(\S+)", self.workflow)
        self.assertTrue(uses)
        for action, ref in uses:
            with self.subTest(action=action):
                self.assertIn(action.split("/")[0], ALLOWED_ACTION_OWNERS)
                self.assertRegex(ref, r"^v\d+$", "pinned by major tag like the other workflows")
        zephyr = (REPO / ".github/workflows/zephyr.yml").read_text()
        for action in ("actions/checkout", "actions/upload-artifact"):
            with self.subTest(pin=action):
                self.assertEqual(pinned_use(HOST.read_text(), action), pinned_use(self.workflow, action))
        for action in ("actions/setup-python", "actions/cache/restore", "actions/cache/save"):
            with self.subTest(pin=action):
                self.assertEqual(pinned_use(zephyr, action), pinned_use(self.workflow, action))

    def test_both_jobs_exist_and_upload_their_report(self):
        for job in JOBS:
            with self.subTest(job=job):
                text = "\n".join(job_text(self.workflow, job))
                self.assertIn("uses: actions/upload-artifact@", text)
                self.assertIn("if: always()", text)
                self.assertIn("retention-days:", text)
                self.assertIn('>> "$GITHUB_STEP_SUMMARY"', text)

    def test_the_two_artifacts_have_distinct_names(self):
        names = re.findall(r"name: (coverage-[a-z-]+)-\$\{\{ github\.run_id \}\}", self.workflow)
        self.assertEqual(sorted(JOBS), sorted(n.removeprefix("coverage-") for n in names))

    def test_build_and_test_failures_stay_visible(self):
        # Only the report steps may continue on error: a failed build or test must show as
        # failed, or the report would be empty without anyone noticing.
        for job in JOBS:
            for step in steps(job_text(self.workflow, job)):
                with self.subTest(job=job, step=step["title"]):
                    continues = "continue-on-error: true" in step["text"]
                    self.assertEqual("id: report" in step["text"], continues)

    def test_a_failed_report_leaves_a_visible_warning(self):
        for job in JOBS:
            with self.subTest(job=job):
                text = "\n".join(job_text(self.workflow, job))
                self.assertIn("steps.report.outcome == 'failure'", text)
                self.assertIn("::warning::", text)

    def test_report_steps_run_after_a_failed_test_step(self):
        for job in JOBS:
            with self.subTest(job=job):
                report = [s for s in steps(job_text(self.workflow, job)) if "id: report" in s["text"]]
                self.assertEqual(1, len(report))
                self.assertIn("if: ${{ !cancelled() && steps.plan.outputs.checks != '0' }}", report[0]["text"])

    def test_jobs_have_a_time_limit(self):
        for job in JOBS:
            with self.subTest(job=job):
                self.assertIn("timeout-minutes:", "\n".join(job_text(self.workflow, job)))

    def test_scripts_the_workflow_runs_exist_and_parse(self):
        named = set(re.findall(r"scripts/(coverage-[a-z-]+\.(?:sh|py))", self.workflow))
        self.assertEqual({"coverage-host.sh", "coverage-native-sim.sh"}, named)
        self.assertTrue((REPO / "scripts/coverage-summary.py").is_file(), "run by both scripts")
        for name in named:
            with self.subTest(script=name):
                self.assertTrue((REPO / "scripts" / name).is_file())
        for script in SCRIPTS:
            with self.subTest(syntax=script.name):
                subprocess.run(["bash", "-n", str(script)], check=True)

    def test_scripts_the_workflow_runs_are_executable_in_the_git_index(self):
        # The workflow calls them by path and CI checks out from the index, so the mode
        # recorded there decides: without 100755 the job stops with "Permission denied".
        named = sorted(set(re.findall(r"scripts/(coverage-[a-z-]+\.(?:sh|py))", self.workflow)))
        self.assertTrue(named)
        for name in named:
            with self.subTest(script=name):
                listing = subprocess.run(["git", "ls-files", "-s", f"scripts/{name}"], cwd=REPO,
                                         capture_output=True, text=True, check=True).stdout
                self.assertTrue(listing.startswith("100755 "), f"scripts/{name}: {listing!r}")

    def test_the_host_build_does_not_edit_the_presets(self):
        script = (REPO / "scripts/coverage-host.sh").read_text()
        for flag in ("-DCMAKE_C_FLAGS=--coverage", "-DCMAKE_CXX_FLAGS=--coverage",
                     "-DCMAKE_EXE_LINKER_FLAGS=--coverage"):
            with self.subTest(flag=flag):
                self.assertIn(flag, script)
        self.assertNotIn("--coverage", (REPO / "CMakePresets.json").read_text())

    def test_the_instrumented_host_run_skips_only_the_symbol_inspecting_test(self):
        # Ssh.cli_entry_symbols runs nm on the entry points' object files and refuses any
        # undefined symbol it does not know. --coverage adds llvm_gcda_* and llvm_gcov_init
        # references, so the test fails only in the instrumented build. It is excluded there
        # by its exact name, with a reason, and still runs in the normal Host job.
        script = (REPO / "scripts/coverage-host.sh").read_text()
        joined = script.replace("\\\n", " ")
        ctest = [line for line in joined.splitlines()
                 if line.lstrip().startswith('ctest --test-dir "$build"')]
        self.assertEqual(1, len(ctest))
        match = re.search(r"\s-E '([^']+)'", ctest[0])
        self.assertIsNotNone(match, "the ctest line itself excludes a test with -E")
        self.assertEqual(r"^Ssh\.cli_entry_symbols$", match.group(1), "exactly one test, by full name")
        self.assertIn("Ssh.cli_entry_symbols", (REPO / "tests/ssh/cli/CMakeLists.txt").read_text())
        self.assertIn("llvm_gcda", script, "the script says why the test is excluded")
        # Approved change (one documentation set): the per-suite text moved to tests/suites.md.
        readme = (REPO / "tests/suites.md").read_text()
        section = readme[readme.index("## Test coverage"):]
        self.assertIn("Ssh.cli_entry_symbols", section, "tests/suites.md documents the exclusion")
        self.assertIn("llvm_gcda", section)

    def test_the_host_report_skips_the_cmake_compiler_probe_directories(self):
        # CMake's compiler-identification probes are built with the coverage flags too. In the
        # first run gcovr stopped on CMakeFiles/3.28.4/CompilerIdC/a-CMakeCCompilerId.gcno with
        # no_working_dir_found, before it wrote any report. Why gcov found no working directory
        # was not established. The probe directories are skipped by name; errors are not
        # ignored, so a component file that gcov cannot resolve still fails the step.
        script = (REPO / "scripts/coverage-host.sh").read_text()
        gcovr = script[script.index("gcovr -r"):]
        match = re.search(r"--exclude-directories '([^']+)'", gcovr)
        self.assertIsNotNone(match, "the report skips the probe directories")
        pattern = re.compile(match.group(1))
        # gcovr matches a filter from the start of the path, like --filter 'components/'.
        base = "/w/crux/build/linux/coverage"
        for excluded in ("CMakeFiles/3.28.4/CompilerIdC", "CMakeFiles/3.28.4/CompilerIdCXX",
                         "CMakeFiles/3.28.4/CompilerIdC/tmp"):
            with self.subTest(excluded=excluded):
                self.assertTrue(pattern.match(f"{base}/{excluded}"))
        # Only directories under CMakeFiles/<version starting with a digit>/CompilerId* match.
        for kept in ("CMakeFiles/crux_time.dir/components/time/src", "CMakeFiles/3.28.4",
                     "CMakeFiles/3.28.4/CMakeTmp", "CMakeFiles/gtest.dir/CompilerIdC",
                     "_deps/googletest-build/CMakeFiles/gtest.dir", "components/time",
                     "CompilerIdC"):
            with self.subTest(kept=kept):
                self.assertIsNone(pattern.match(f"{base}/{kept}"))
        self.assertNotIn("--gcov-ignore-errors", script)

    def test_native_sim_measures_a_named_set_and_keeps_repository_sources_only(self):
        script = (REPO / "scripts/coverage-native-sim.sh").read_text()
        for suite in ("tests/time/zephyr", "tests/logging/zephyr", "tests/system/zephyr",
                      "tests/native/file_fatfs"):
            with self.subTest(suite=suite):
                self.assertIn(suite, script)
        self.assertIn("--enable-coverage", script)
        self.assertIn('-r "$repo"', script, "report paths are relative to this repository")


if __name__ == "__main__":
    unittest.main()
