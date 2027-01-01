# SPDX-License-Identifier: Apache-2.0
"""Check the stages and stage switches of the root Jenkinsfile (docs/ci.md#stage-switches).

The rules held here:

- the pipeline has the nine common stages in order, and stageModes() sets each one in one place,
- every switch is blocking, warning or off, and a stage without content is off and can only fail,
- every stage obeys its switch, and an off stage is skipped before an agent is taken,
- warning mode marks the stage and the build UNSTABLE, never SUCCESS, and lets an abort through,
- a stage with content that is off marks the build UNSTABLE, so such a build is never green,
- Host coverage and the SonarCloud analysis run for every change in Code Analysis, and the CI
  image has llvm-cov-18,
- Quality Gate passes only on the gate status OK of this build's analysis,
- the job stages run in the image of scripts/ci/jenkins/ci-image.sh, and the registry login and
  the organisation CA reach only that script, never a job container,
- a job container can write its cache and HOME whatever the agent's user ID: the cache is a folder
  of the agent's user, not a named volume, and HOME is the stage folder,
- each job stage archives build/ci/ and the SBOMs that its checks write, at the paths where they
  write them,
- Publish (provisional) sends this build's JUnit reports and SBOMs, and development images when their
  package is named, to Azure Artifacts only from a build of
  the main branch and only when its settings are set; otherwise it is not built and takes no agent.
  The token is bound only around the publish script, on the agent, never in a job container,
- docs/ci.md lists the same stages and defaults, what is archived for how long, and the Publish
  settings.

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
WITHOUT_CONTENT = ["Security Scan", "Package", "Sign"]
# The site values without which Publish does nothing (docs/ci.md#azure-artifacts).
PUBLISH_SETTINGS = ["CRUX_AZURE_ARTIFACTS_ORGANIZATION", "CRUX_AZURE_ARTIFACTS_FEED",
                    "CRUX_AZURE_ARTIFACTS_PACKAGE", "CRUX_AZURE_ARTIFACTS_CREDENTIALS"]
PUBLISH_OPTIONS = ["CRUX_AZURE_ARTIFACTS_PROJECT", "CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE"]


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
        # Publish is warning while the artefact process is provisional (docs/ci.md#azure-artifacts);
        # without its settings it is not built, so the default changes nothing until they are set.
        self.assertEqual({"Checkout": "blocking", "Prepare CI Image": "blocking", "Build and Test": "blocking",
                          "Code Analysis": "warning", "Quality Gate": "warning",
                          **{name: "off" for name in WITHOUT_CONTENT}, "Publish": "warning"}, self.modes)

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

    def test_only_a_job_with_no_check_selected_or_a_skipped_publish_is_not_built(self):
        # The two catchErrors that leave the build result alone mark the stage NOT_BUILT (grey):
        # when the tier selects no check of the job, and when Publish has nothing to do (not the
        # main branch, or not set up); nothing ever sets a stage to SUCCESS.
        self.assertEqual(["buildResult: 'SUCCESS', stageResult: 'NOT_BUILT'"] * 2,
                         re.findall(r"buildResult: 'SUCCESS', stageResult: '\w+'", self.text))
        self.assertIn("catchError(buildResult: 'SUCCESS', stageResult: 'NOT_BUILT')", function(self.text, "runPublish"))
        self.assertNotRegex(self.text, r"stageResult: 'SUCCESS'")
        job = function(self.text, "selectAndRun")
        self.assertIn('String count = sh(returnStdout: true, script: "scripts/ci/run-tier.sh \\"\\$TIER\\" '
                      '--job ${job} --count").trim()', job)
        self.assertRegex(job, r"if \(count == '0'\) \{\n(.*\n)?\s+catchError\(buildResult: 'SUCCESS', "
                              r"stageResult: 'NOT_BUILT'\) \{\n\s+error\(")
        self.assertIn('} else {\n            sh "scripts/ci/jenkins/run-job.sh ${job}"', job)
        run = self.text[self.text.index("def runJob(String job, String name, String tier, boolean image) {"):]
        run = run[:run.index("\n}\n")]
        self.assertLess(run.index("gated(name) {"), run.index("selectAndRun(job, tier)"))

    def test_every_step_runs_under_its_stage_switch(self):
        for name, body in self.stages:
            with self.subTest(stage=name):
                if name in WITHOUT_CONTENT:
                    continue
                calls = re.findall(r"(?:run\w*|prepareImage)\(([^)]*)\)", body)
                self.assertTrue(calls)
                for call in calls:
                    if name == "Build and Test":
                        self.assertRegex(call, r"^'[\w-]+'$")  # runJob(job) runs under 'Build and Test'
                    else:
                        self.assertTrue(call.startswith(f"'{name}'") or f", '{name}'" in call, call)
        self.assertIn("runJob(job, 'Build and Test', env.TIER, true)", self.text)
        self.assertIn("runJob(job, 'Build and Test', env.TIER, false)", self.text)
        for helper in ["runScript", "prepareImage", "runJob(String job, String name, String tier, boolean image)",
                       "runAnalysis", "runQualityGate", "runPublish"]:
            self.assertIn("gated(name) {", function(self.text, helper.split("(")[0]) if "(" not in helper
                          else self.text[self.text.index(f"def {helper}"):])

    def test_a_stage_with_content_switched_off_marks_the_build_unstable(self):
        report = function(self.text, "reportStageSwitches")
        self.assertIn("if (modes[name] == 'off' && !(name in stagesWithoutContent())) {\n            unstable(", report)
        self.assertIn("(no content yet)", report)
        post = self.text[self.text.index("\n    post {"):]
        self.assertIn("always {\n            script { reportStageSwitches() }", post)

    def test_messages_name_the_action_and_the_page(self):
        for message in re.findall(r'(?:error|unstable)\("([^"]+)"\)', self.text):
            with self.subTest(message=message[:40]):
                self.assertRegex(message, r"\. See docs/ci\.md#(stage-switches|sonarcloud|jenkins|azure-artifacts)\.$")

    def test_groovy_avoids_closures_over_collections(self):
        # Pipeline Groovy does not fully support collection.each
        # (https://www.jenkins.io/doc/book/pipeline/syntax/, Declarative Pipeline limitations).
        self.assertNotRegex(self.text, r"\.(each|collect|findAll)\s*\{")


class OptionalSuitesTest(unittest.TestCase):
    """The suites that need the wolf libraries run only when a person asks for them (docs/ci.md#wolf-suites)."""

    @classmethod
    def setUpClass(cls):
        cls.text = JENKINSFILE.read_text()

    def test_the_stage_is_off_unless_the_parameter_is_set(self):
        self.assertIn("booleanParam(name: 'WOLF_SUITES', defaultValue: false,", self.text)
        build = dict(top_level_stages(self.text))["Build and Test"]
        self.assertRegex(build, r"stage\('wolf-suites'\) \{\n\s+when \{ beforeAgent true; "
                                r"expression \{ params\.WOLF_SUITES \} \}\n\s+agent .*\n"
                                r"\s+steps \{ script \{ runOptionalSuites\('wolf-suites'\) \} \}")
        # The parameter and the stage's condition are its only uses, so nothing else can switch the stage on.
        self.assertEqual(2, self.text.count("WOLF_SUITES"))
        self.assertEqual(1, self.text.count("runOptionalSuites('"))

    def test_the_stage_keeps_no_build_output(self):
        body = function(self.text, "runOptionalSuites")
        self.assertIn("gated('Build and Test') {", body)
        self.assertNotRegex(body, r"archiveArtifacts|stash|junit|publish")
        self.assertRegex(body, r"finally \{\n\s+dir\('\.\.'\) \{\n\s+deleteDir\(\)")


class CoverageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = JENKINSFILE.read_text()
        cls.stages = dict(top_level_stages(cls.text))

    def test_host_coverage_and_the_analysis_run_for_every_change_in_code_analysis(self):
        self.assertIn("stage('sonar') {", self.stages["Code Analysis"])
        self.assertIn("runAnalysis('Code Analysis')", self.stages["Code Analysis"])
        # Approved change (one coverage gate, ADR-0009 T12): coverage-host also runs in the blocking
        # Build and Test stage, for its gate; the sonar stage still measures for the report.
        self.assertIn("runJob('coverage-host')", self.stages["Build and Test"])
        self.assertIn("runJob('coverage-native-sim')", self.stages["Build and Test"])
        analysis = function(self.text, "runAnalysis")
        self.assertIn("inImage {", analysis)
        self.assertEqual(3, analysis.count("sh 'scripts/ci/jenkins/sonar.sh'"))

    def test_sonar_credentials_reach_only_the_analysis(self):
        analysis = function(self.text, "runAnalysis")
        self.assertIn("withSonarQubeEnv(server)", analysis)
        self.assertIn("withCredentials([string(credentialsId: token, variable: 'SONAR_TOKEN')])", analysis)
        self.assertEqual(1, self.text.count("withSonarQubeEnv("))
        self.assertEqual(1, self.text.count("variable: 'SONAR_TOKEN'"))
        self.assertNotIn("sonar.token", self.text)
        self.assertNotIn("sonar.login", self.text)

    def test_the_quality_gate_passes_only_on_ok(self):
        self.assertIn("runQualityGate('Quality Gate')", self.stages["Quality Gate"])
        gate = function(self.text, "runQualityGate")
        self.assertIn("if (gate.status != 'OK') {\n                    error(", gate)
        self.assertIn("} else if (!env.CRUX_SONAR_GATE) {\n            error(", gate)
        self.assertIn("} else if (env.CRUX_SONAR_GATE != 'OK') {\n            error(", gate)
        self.assertIn("timeout(time:", gate)
        self.assertIn("env.CRUX_SONAR_GATE = readFile('build/ci/sonar/quality-gate.txt').trim()",
                      function(self.text, "runAnalysis"))

    def test_the_ci_image_has_llvm_cov_at_the_clang_version(self):
        text = DOCKERFILE.read_text()
        clang = re.search(r"\bclang-18=(\S+)", text).group(1)
        self.assertRegex(text, rf"\bllvm-18={re.escape(clang)} ")
        coverage = REPO / ".github/workflows/coverage.yml"
        if coverage.is_file():  # a copy without .github/ has no workflow to compare
            self.assertIn(f"llvm-18={clang}", coverage.read_text())


class ImageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = JENKINSFILE.read_text()
        cls.stages = dict(top_level_stages(cls.text))

    def test_prepare_ci_image_prepares_records_and_hands_on_the_image(self):
        self.assertIn("prepareImage('Prepare CI Image')", self.stages["Prepare CI Image"])
        prepare = function(self.text, "prepareImage")
        self.assertIn("env.CRUX_CI_IMAGE = imageScript('scripts/ci/jenkins/ci-image.sh prepare')", prepare)
        self.assertIn("artifacts: 'build/ci/ci-image.txt'", prepare)
        self.assertNotIn("prepare-image.sh", self.text)

    def test_every_container_stage_runs_in_the_ensured_image(self):
        inside = function(self.text, "inImage")
        self.assertIn("String image = imageScript('scripts/ci/jenkins/ci-image.sh ensure')", inside)
        self.assertIn("docker.image(image).inside(\"${bindMount(cache, '/opt/crux-cache')} "
                      "${bindMount(stage, stage)}\") {", inside)
        self.assertNotIn("dockerfile {", self.text)

    def test_the_container_user_owns_its_cache_and_home(self):
        # Docker Pipeline runs the container as the agent's uid:gid and does not pass the agent's
        # HOME. A named volume takes the owner of the image's /opt/crux-cache (vscode, uid 1000), and
        # HOME is / for a uid the image does not know, so neither is writable on such an agent.
        inside = function(self.text, "inImage")
        self.assertNotIn("crux-ci-cache", self.text)
        self.assertIn("String cache = sh(returnStdout: true, script: 'scripts/ci/jenkins/cache-dir.sh').trim()",
                      inside)
        self.assertIn("String stage = stageFolder(pwd())", inside)
        self.assertRegex(inside, r"withEnv\(\[\"HOME=\$\{stage\}\"\]\) \{\n\s+body\(\)")
        self.assertLess(inside.index("cache-dir.sh"), inside.index(".inside("))

    def test_the_container_gets_the_folder_above_the_checkout_at_the_same_path(self):
        # Docker Pipeline mounts only the workspace (<stage workspace>/crux) and its @tmp sibling;
        # run-job.sh and bootstrap-zephyr.sh write the tools and the west workspace one level up.
        folder = function(self.text, "stageFolder")
        # Plain String methods only, which the script-security sandbox allows; no java.io.File.
        self.assertIn("return workspace.substring(0, workspace.lastIndexOf('/'))", folder)
        self.assertNotRegex(folder, r"\bnew File\b|\.getParent|\.parent\b|Paths\.")
        mount = function(self.text, "bindMount")
        self.assertIn("def bindMount(String host, String container) {", mount)
        # Single-quoted for the shell-like tokenizer of inside(), with the rw,z options that Docker
        # Pipeline gives its own mounts, so SELinux agents relabel the folder for the container.
        self.assertIn("return \"-v '${host}:${container}:rw,z'\"", mount)
        # A single quote cannot be carried inside single quotes, so it stops with an error.
        self.assertIn("if (host.contains(\"'\")) {", mount)
        self.assertIn("error(", mount)

    def test_the_registry_login_and_the_ca_reach_only_the_image_script(self):
        self.assertEqual(1, self.text.count("docker.withRegistry("))
        self.assertIn("docker.withRegistry(", function(self.text, "imageScript"))
        self.assertEqual(1, self.text.count("variable: 'CRUX_CI_ORG_CA_FILE'"))
        ca = function(self.text, "caScript")
        self.assertIn("withCredentials([file(credentialsId: ca, variable: 'CRUX_CI_ORG_CA_FILE')]) {\n"
                      "            out = sh(returnStdout: true, script: script).trim()\n        }", ca)
        self.assertNotIn("CRUX_CI_ORG_CA_FILE", function(self.text, "inImage").split("inside(")[1])

    def test_a_rebuild_is_a_build_parameter(self):
        self.assertIn("booleanParam(name: 'REBUILD_IMAGE', defaultValue: false,", self.text)
        self.assertIn("CRUX_CI_IMAGE_REBUILD = \"${params.REBUILD_IMAGE ? '1' : '0'}\"", self.text)

    def test_only_the_default_branch_pushes_the_image(self):
        self.assertIn("CRUX_CI_IMAGE_PUSH = \"${env.BRANCH_NAME == 'main' ? '1' : '0'}\"", self.text)

    def test_no_organisation_value_is_committed(self):
        # Registry, credential IDs and analysis keys come from the Jenkins environment.
        for setting in ["CRUX_CI_REGISTRY", "CRUX_CI_REGISTRY_CREDENTIALS", "CRUX_CI_ORG_CA_CREDENTIALS",
                        "CRUX_SONAR_CREDENTIALS", "CRUX_SONAR_SERVER", "CRUX_SONAR_ORGANIZATION",
                        "CRUX_SONAR_PROJECT_KEY"] + PUBLISH_SETTINGS + PUBLISH_OPTIONS:
            with self.subTest(setting=setting):
                self.assertNotRegex(self.text, rf"\b{setting}\s*=")


def check_run(checks, check_id):
    """Return the text of one [[check]] block of scripts/ci/checks.toml."""
    start = checks.index(f'\nid = "{check_id}"\n')
    end = checks.find("\n[[check]]", start)
    return checks[start:end if end != -1 else len(checks)]


class ArchiveTest(unittest.TestCase):
    # The SBOMs that the Jenkins jobs write, each relative to the stage workspace (the checkout).
    SBOMS = {
        "build/base/spdx/**": "base-sbom",
        "build/zephyr/core-product/spdx/**": "product-template",
        "build/zephyr/core-product/spdx3/**": "product-template",
        "web/crux-web.cdx.json": "web-client-sbom",
    }

    @classmethod
    def setUpClass(cls):
        cls.text = JENKINSFILE.read_text()
        start = cls.text.index("def runJob(String job, String name, String tier, boolean image) {")
        cls.run_job = cls.text[start:cls.text.index("\n}\n", start)]

    def archived(self):
        found = re.findall(r"archiveArtifacts allowEmptyArchive: true, artifacts: '([^']+)'", self.run_job)
        self.assertEqual(1, len(found))
        return found[0].split(",")

    def test_each_job_stage_archives_its_reports_and_the_sboms(self):
        # Ant patterns of archiveArtifacts, comma-separated, relative to the workspace.
        self.assertEqual(["build/ci/**"] + list(self.SBOMS), self.archived())
        # In the finally block, so a failed job keeps what it wrote.
        self.assertLess(self.run_job.index("} finally {"), self.run_job.index("archiveArtifacts"))
        self.assertLess(self.run_job.index("archiveArtifacts"), self.run_job.index("deleteDir()"))

    def test_the_patterns_are_where_the_checks_write_the_sboms(self):
        checks = (REPO / "scripts/ci/checks.toml").read_text()
        # base-sbom runs from the west workspace, one level above the checkout crux/.
        base = check_run(checks, "base-sbom")
        self.assertIn("cd ..\n", base)
        self.assertIn("west spdx -d crux/build/base\n", base)
        self.assertIn('run = "cd web && npm run --silent sbom > crux-web.cdx.json"',
                      check_run(checks, "web-client-sbom"))
        self.assertIn('run = "scripts/test-product-template.sh', check_run(checks, "product-template"))
        template = (REPO / "scripts/test-product-template.sh").read_text()
        self.assertIn('build="$repo/build/zephyr/core-product"', template)
        self.assertIn('west spdx -d "$build" \\\n', template)
        self.assertIn('-s "$build/spdx3")', template)

    def test_docs_ci_lists_what_is_archived_and_for_how_long(self):
        text = CI_DOC.read_text()
        section = text[text.index("### Archived files"):]
        section = section[:section.index("\n### ", 1)]
        for pattern in ["build/ci/**"] + list(self.SBOMS):
            with self.subTest(pattern=pattern):
                self.assertIn(f"`{pattern.rstrip('*')}`", section)
        keep = re.search(r"numToKeepStr: '(\d+)'", self.text).group(1)
        self.assertIn(f"last {keep} builds", section)


class PublishTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = JENKINSFILE.read_text()
        cls.stages = dict(top_level_stages(cls.text))
        cls.publish = function(cls.text, "runPublish")
        cls.skip = function(cls.text, "publishSkipReason")
        cls.image = function(cls.text, "buildDevImage")

    def test_the_stage_runs_the_publish_helper(self):
        self.assertIn("steps { script { runPublish('Publish') } }", self.stages["Publish"])
        self.assertIn("gated(name) {", self.publish)

    def test_only_a_build_of_the_main_branch_publishes(self):
        # A change request build, forks included, has CHANGE_ID; only main pushes the CI image too.
        self.assertIn("if (env.BRANCH_NAME != 'main' || env.CHANGE_ID) {\n        return ", self.skip)

    def test_nothing_is_published_without_every_setting(self):
        for setting in PUBLISH_SETTINGS:
            with self.subTest(setting=setting):
                self.assertIn(f"'{setting}': env.{setting}", self.skip)
        self.assertNotIn("CRUX_AZURE_ARTIFACTS_PROJECT", self.skip)  # empty: a feed of the organisation

    def test_a_skipped_publish_is_not_built_and_takes_no_agent(self):
        self.assertRegex(self.publish, r"String skip = publishSkipReason\(\)\n\s+if \(skip\) \{\n"
                                       r"\s+catchError\(buildResult: 'SUCCESS', stageResult: 'NOT_BUILT'\) \{\n"
                                       r"\s+error\(\"\$\{skip\}, so nothing was published\. "
                                       r"See docs/ci\.md#azure-artifacts\.\"\)\n\s+\}\n\s+return\n")
        self.assertLess(self.publish.index("publishSkipReason()"), self.publish.index("node('azure-cli') {"))
        # The stage itself takes no agent: an agent label nobody has set up would wait for ever.
        self.assertNotIn("agent", self.stages["Publish"])

    def test_the_script_gets_this_build_archive_to_choose_from(self):
        # The script copies only the allowed files of the archive into the package folder.
        node = self.publish[self.publish.index("node('azure-cli') {"):]
        # An agent may still hold files of an aborted build, so the folder is emptied first.
        self.assertLess(node.index("deleteDir()"), node.index("checkout scm"))
        self.assertLess(node.index("checkout scm"), node.index("unarchive mapping: ['**': 'build/publish/archive/']"))
        self.assertLess(node.index("unarchive"), node.index("withCredentials("))
        self.assertLess(node.index("} finally {"), node.rindex("deleteDir()"))
        self.assertEqual(2, node.count("deleteDir()"))

    def test_the_script_gets_the_commit_of_the_checkout(self):
        # In a node block, checkout returns the SCM variables and does not set them in env
        # (SCMStep.java of workflow-scm-step), so the commit is passed on explicitly.
        self.assertIn("def scmVars = checkout scm", self.publish)
        # An absent value must reach the script as empty, not as the text "null".
        self.assertRegex(self.publish, r"withEnv\(\[\"GIT_COMMIT=\$\{scmVars\.GIT_COMMIT \?: ''\}\"\]\) \{\n"
                                       r"\s+withCredentials\(")

    def test_the_images_are_built_only_when_their_package_is_named(self):
        self.assertIn("boolean images = (env.CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE ?: '').trim() as boolean", self.publish)
        self.assertRegex(self.publish, r"if \(images\) \{\n\s+buildDevImage\(\)\n")
        self.assertLess(self.publish.index("return\n"), self.publish.index("buildDevImage()"))
        self.assertLess(self.publish.index("buildDevImage()"), self.publish.index("node('azure-cli') {"))
        self.assertRegex(self.publish, r"if \(images\) \{\n\s+unstash 'dev-image'\n")

    def test_the_images_are_built_in_the_ci_image_without_the_token_and_never_archived(self):
        # A stash ends with the build; the archive does not (docs/ci.md#azure-artifacts).
        self.assertIn('ws("crux-ci/${env.BUILD_TAG}/publish-image/crux") {', self.image)
        self.assertIn("inImage { sh 'scripts/ci/jenkins/build-dev-image.sh build/publish/images' }", self.image)
        self.assertIn("stash name: 'dev-image', includes: 'build/publish/images/**'", self.image)
        self.assertRegex(self.image, r"\} finally \{\n\s+dir\('\.\.'\) \{\n\s+deleteDir\(\)")
        self.assertNotIn("withCredentials", self.image)
        self.assertNotIn("archiveArtifacts", self.image)
        for patterns in re.findall(r"archiveArtifacts [^\n]*artifacts: '([^']+)'", self.text):
            self.assertNotIn("publish", patterns)
        self.assertNotIn("preserveStashes", self.text)

    def test_the_token_is_bound_only_around_the_publish_script_on_the_agent(self):
        self.assertEqual(1, self.text.count("variable: 'AZURE_DEVOPS_EXT_PAT'"))
        self.assertRegex(self.publish,
                         r"withCredentials\(\[string\(credentialsId: env\.CRUX_AZURE_ARTIFACTS_CREDENTIALS\.trim\(\), "
                         r"variable: 'AZURE_DEVOPS_EXT_PAT'\)\]\) \{\n"
                         r"\s+sh 'scripts/ci/jenkins/publish-azure-artifacts\.sh build/publish/archive build/publish/images'\n\s+\}")
        # Never in a job container, the CI image or the pipeline environment.
        self.assertNotIn("inImage", self.publish)
        self.assertNotIn("docker", self.publish)
        environment = self.text[self.text.index("    environment {"):self.text.index("    stages {")]
        self.assertNotIn("AZURE", environment)


class DocumentationTest(unittest.TestCase):
    def test_the_publish_settings_are_documented_as_provisional(self):
        text = CI_DOC.read_text()
        section = text[text.index("### Azure Artifacts"):]
        section = section[:section.index("\n### ", 1)]
        self.assertIn("provisional", section)
        for setting in PUBLISH_SETTINGS + PUBLISH_OPTIONS:
            with self.subTest(setting=setting):
                self.assertIn(f"`{setting}`", section)
        # The package contents: the JUnit reports and the SBOMs of Archived files, nothing else.
        for pattern in ["build/ci/*.junit.xml"] + [sbom.rstrip("*") for sbom in ArchiveTest.SBOMS]:
            with self.subTest(pattern=pattern):
                self.assertIn(f"`{pattern}`", section)
        for excluded in ["build/ci/logs/", "build/ci/sonar/", "build/ci/ci-image.txt"]:
            with self.subTest(excluded=excluded):
                self.assertIn(f"`{excluded}`", section)
        self.assertIn("timeout", section)  # a missing azure-cli agent waits for the build timeout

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
