# SPDX-License-Identifier: Apache-2.0
"""Check the stages and stage switches of the root Jenkinsfile (docs/ci.md#stage-switches).

The rules held here:

- the pipeline has the nine common stages in order, and stageModes() sets each one in one place,
- every switch is blocking, warning or off, and a stage without content is off and can only fail,
- every stage obeys its switch, and an off stage is skipped before an agent is taken,
- warning mode marks the stage and the build UNSTABLE, never SUCCESS, and lets an abort through,
- a stage with content that is off marks the build UNSTABLE, so such a build is never green,
- Host coverage runs for every change in Code Analysis, and the CI image has llvm-cov-18,
- docs/ci.md lists the same stages and defaults.

The Jenkinsfile is read as text: no Jenkins runs here, so these tests prove the file's shape,
not its behaviour on a server.
"""
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
JENKINSFILE = REPO / "Jenkinsfile"
DOCKERFILE = REPO / ".devcontainer/Dockerfile"
CI_DOC = REPO / "docs/ci.md"
STAGES = ["Checkout", "Prepare CI Image", "Build and Test", "Code Analysis", "Quality Gate",
          "Security Scan", "Package", "Sign", "Publish"]
WITHOUT_CONTENT = ["Quality Gate", "Security Scan", "Package", "Sign", "Publish"]


def function(text, name):
    """Return the body of a top-level Groovy function."""
    start = text.index(f"def {name}(")
    end = text.index("\n}\n", start)
    return text[start:end]


def top_level_stages(text):
    """Return [(name, body)] of the stages directly under pipeline { stages { ... } }."""
    pipeline = text[text.index("pipeline {"):]
    found = list(re.finditer(r"^        stage\('([^']+)'\) \{$", pipeline, re.MULTILINE))
    bodies = []
    for number, match in enumerate(found):
        end = found[number + 1].start() if number + 1 < len(found) else pipeline.index("\n    post {")
        bodies.append((match.group(1), pipeline[match.end():end]))
    return bodies


class StageSwitchTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = JENKINSFILE.read_text()
        cls.modes = dict(re.findall(r"^\s+'([^']+)'\s*: '(\w+)',$", function(cls.text, "stageModes"), re.MULTILINE))
        cls.without = re.findall(r"'([^']+)'", function(cls.text, "stagesWithoutContent"))
        cls.stages = top_level_stages(cls.text)

    def test_the_pipeline_has_the_nine_stages_in_order(self):
        self.assertEqual(STAGES, [name for name, _ in self.stages])

    def test_one_switch_per_stage_with_a_valid_mode(self):
        self.assertEqual(STAGES, list(self.modes))
        for name, mode in self.modes.items():
            with self.subTest(stage=name):
                self.assertIn(mode, ["blocking", "warning", "off"])

    def test_the_safe_defaults(self):
        # A change of default is a decision: change this test with it.
        self.assertEqual({"Checkout": "blocking", "Prepare CI Image": "blocking", "Build and Test": "blocking",
                          "Code Analysis": "warning", **{name: "off" for name in WITHOUT_CONTENT}}, self.modes)

    def test_every_stage_obeys_its_switch_before_taking_an_agent(self):
        for name, body in self.stages:
            with self.subTest(stage=name):
                self.assertIn(f"when {{ beforeAgent true; expression {{ stageOn('{name}') }} }}",
                              body.splitlines()[1])

    def test_a_stage_without_content_is_off_and_can_only_fail(self):
        self.assertEqual(WITHOUT_CONTENT, self.without)
        for name, body in self.stages:
            with self.subTest(stage=name):
                if name in WITHOUT_CONTENT:
                    self.assertEqual("off", self.modes[name])
                    self.assertIn(f"steps {{ script {{ noContent('{name}') }} }}", body)
                else:
                    self.assertNotIn("noContent", body)
        self.assertIn("error(", function(self.text, "noContent"))

    def test_a_wrong_switch_fails_the_build(self):
        check = function(self.text, "stageMode")
        self.assertIn("if (!(mode in ['blocking', 'warning', 'off'])) {\n        error(", check)
        self.assertIn("if (mode != 'off' && name in stagesWithoutContent()) {\n        error(", check)
        self.assertIn("return stageMode(name) != 'off'", function(self.text, "stageOn"))

    def test_every_switch_is_checked_before_any_stage_runs(self):
        # stageOn() runs in the when of every stage, Checkout first, and checks all nine switches
        # there, so a wrong switch of a later stage fails the build before Checkout runs.
        self.assertEqual(STAGES, re.findall(r"'([^']+)'", function(self.text, "stageNames")))
        self.assertTrue(function(self.text, "stageOn").split("\n")[1].strip() == "checkStageSwitches()")
        check = function(self.text, "checkStageSwitches")
        self.assertIn("for (String name in modes.keySet()) {\n        if (!(name in stageNames())) {\n            error(", check)
        self.assertIn("for (String name in stageNames()) {\n        stageMode(name)", check)
        self.assertEqual("Checkout", self.stages[0][0])

    def test_warning_mode_is_unstable_and_lets_an_abort_through(self):
        gated = function(self.text, "gated")
        self.assertIn("if (stageMode(name) == 'warning') {", gated)
        self.assertIn("catchError(buildResult: 'UNSTABLE', stageResult: 'UNSTABLE', catchInterruptions: false,", gated)
        self.assertNotRegex(self.text, r"\|\| true|returnStatus|warnError")

    def test_only_a_job_with_no_check_selected_is_not_built(self):
        # The one catchError that leaves the build result alone marks the stage NOT_BUILT (grey),
        # and only when the tier selects no check of the job; nothing ever sets a stage to SUCCESS.
        self.assertEqual(["buildResult: 'SUCCESS', stageResult: 'NOT_BUILT'"],
                         re.findall(r"buildResult: 'SUCCESS', stageResult: '\w+'", self.text))
        self.assertNotRegex(self.text, r"stageResult: 'SUCCESS'")
        start = self.text.index("def runJob(String job, String name, String tier) {")
        job = self.text[start:self.text.index("\n}\n", start)]
        self.assertIn('String count = sh(returnStdout: true, script: "scripts/ci/run-tier.sh \\"\\$TIER\\" '
                      '--job ${job} --count").trim()', job)
        self.assertRegex(job, r"if \(count == '0'\) \{\n(.*\n)?\s+catchError\(buildResult: 'SUCCESS', "
                              r"stageResult: 'NOT_BUILT'\) \{\n\s+error\(")
        self.assertIn('} else {\n                    sh "scripts/ci/jenkins/run-job.sh ${job}"', job)
        self.assertLess(job.index("gated(name) {"), job.index("String count"))

    def test_every_step_runs_under_its_stage_switch(self):
        for name, body in self.stages:
            with self.subTest(stage=name):
                if name in WITHOUT_CONTENT:
                    continue
                calls = re.findall(r"run(?:Script|Job)\(([^)]*)\)", body)
                self.assertTrue(calls)
                for call in calls:
                    if name == "Build and Test":
                        self.assertRegex(call, r"^'[\w-]+'$")  # runJob(job) runs under 'Build and Test'
                    else:
                        self.assertTrue(call.startswith(f"'{name}'") or f", '{name}'" in call, call)
        self.assertIn("runJob(job, 'Build and Test', env.TIER)", self.text)
        for helper in ["runScript", "runJob(String job, String name, String tier)"]:
            self.assertIn("gated(name) {", self.text[self.text.index(f"def {helper}"):])

    def test_a_stage_with_content_switched_off_marks_the_build_unstable(self):
        report = function(self.text, "reportStageSwitches")
        self.assertIn("if (modes[name] == 'off' && !(name in stagesWithoutContent())) {\n            unstable(", report)
        self.assertIn("(no content yet)", report)
        post = self.text[self.text.index("\n    post {"):]
        self.assertIn("always {\n            script { reportStageSwitches() }", post)

    def test_messages_name_the_action_and_the_page(self):
        for message in re.findall(r'(?:error|unstable)\("([^"]+)"\)', self.text):
            with self.subTest(message=message[:40]):
                self.assertTrue(message.endswith("See docs/ci.md#stage-switches."), message)

    def test_groovy_avoids_closures_over_collections(self):
        # Pipeline Groovy does not fully support collection.each
        # (https://www.jenkins.io/doc/book/pipeline/syntax/, Declarative Pipeline limitations).
        self.assertNotRegex(self.text, r"\.(each|collect|findAll)\s*\{")


class CoverageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stages = dict(top_level_stages(JENKINSFILE.read_text()))

    def test_host_coverage_runs_for_every_change_in_code_analysis(self):
        self.assertIn("runJob('coverage-host', 'Code Analysis', 'nightly')", self.stages["Code Analysis"])
        self.assertNotIn("coverage-host", self.stages["Build and Test"])
        self.assertIn("runJob('coverage-native-sim')", self.stages["Build and Test"])

    def test_the_ci_image_has_llvm_cov_at_the_clang_version(self):
        text = DOCKERFILE.read_text()
        clang = re.search(r"\bclang-18=(\S+)", text).group(1)
        self.assertRegex(text, rf"\bllvm-18={re.escape(clang)} ")
        coverage = REPO / ".github/workflows/coverage.yml"
        if coverage.is_file():  # a copy without .github/ has no workflow to compare
            self.assertIn(f"llvm-18={clang}", coverage.read_text())


class DocumentationTest(unittest.TestCase):
    def test_the_switch_table_matches_the_jenkinsfile(self):
        text = CI_DOC.read_text()
        section = text[text.index("### Stage switches"):]
        section = section[:section.index("\n### ", 1)]
        rows = re.findall(r"^\| \d \| ([A-Za-z ]+?) \| `(\w+)` \|", section, re.MULTILINE)
        modes = dict(re.findall(r"^\s+'([^']+)'\s*: '(\w+)',$", function(JENKINSFILE.read_text(), "stageModes"),
                                re.MULTILINE))
        self.assertEqual(list(modes.items()), rows)


if __name__ == "__main__":
    unittest.main()
