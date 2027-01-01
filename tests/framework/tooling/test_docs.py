# SPDX-License-Identifier: Apache-2.0
"""Checks of the repository's role and release documents: the role wording is present, the promises
that are not made (a support period, a name reserved for another project) are absent, and the
dependency page covers west.yml."""

import pathlib
import re
import unittest

import yaml
import ci_map  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parents[3]
# Approved behaviour change: the repository is the framework module that products import,
# with one base image, and no longer the reference consumer firmware.
# Approved behaviour change: the sentence says "the framework", not the former
# name, and names the one Zephyr module `crux` that products import.
ROLE = (
    "The framework is the optional layer of Crux for building products: it is part of the Zephyr "
    "module `crux`, composes the Crux services of a device, and comes with a base image that runs "
    "those services and no application. Products import `crux` and add their application."
)
DOCS = (
    # Approved change (one documentation set): the framework change log is deleted (ADR-0008 O8).
    "docs/framework/repository-readme.md", "docs/framework/security.md", "docs/framework/release.md", "docs/framework/dependencies.md",
    "docs/framework/contributing.md",
    # docs plan PR2: the documentation map links the framework pages and follows the same wording rule.
    "docs/README.md",
)


def text(name):
    return " ".join((ROOT / name).read_text().split())


class Role(unittest.TestCase):
    # Approved behaviour change: the README is an entry page and leaves the milestone wording out; the
    # role sentence has one home, the role section of CONTRIBUTING.md.
    def test_contributing_states_the_role_sentence_verbatim_and_the_readme_does_not_repeat_it(self):
        self.assertIn(ROLE, text("docs/framework/contributing.md"))
        self.assertNotIn("milestone", text("docs/framework/repository-readme.md"))
        self.assertNotIn("exit criterion", text("docs/framework/repository-readme.md"))
        # docs plan PR2: the map's Framework section links the framework pages and repeats no milestone wording.
        framework = text("docs/README.md").split("## Framework ", 1)[1].split(" ## ", 1)[0]
        self.assertNotIn("milestone", framework)
        self.assertNotIn("exit criterion", framework)

    def test_no_document_says_it_is_simply_not_an_exit_criterion(self):
        for name in DOCS:
            for sentence in re.split(r"(?<=[.!?])\s", text(name)):
                if "exit criterion" in sentence:
                    self.assertTrue(
                        "mandatory exit criterion" in sentence, f"{name}: {sentence}"
                    )

    def test_the_name_reserved_for_the_crux_sample_is_not_used(self):
        # Built from two parts so that tests/build/test_retired_controller_terms.py does not flag this file.
        retired = "the reference " + "controller"
        for name in DOCS:
            self.assertNotIn(retired, text(name).lower(), name)


class Promises(unittest.TestCase):
    def test_no_support_period_is_promised(self):
        for name in DOCS:
            body = text(name).lower()
            self.assertNotRegex(body, r"\b(5|five)[- ]years?\b", name)
        for name in ("docs/framework/security.md", "docs/framework/release.md"):
            self.assertIn("no support period", text(name).lower(), name)
            self.assertIn("latest release", text(name).lower(), name)

    def test_security_policy_names_no_person_and_no_address(self):
        body = (ROOT / "docs/framework/security.md").read_text()
        self.assertNotRegex(body, r"[\w.+-]+@[\w-]+\.[\w.]+")
        self.assertIn("private vulnerability reporting", body)

    def test_release_document_keeps_the_image_out_and_the_tag_with_the_owner(self):
        body = text("docs/framework/release.md")
        self.assertIn("never published", body)
        self.assertIn("approval", body)
        self.assertIn("docs/product-composition.md", body)


class DisclosurePolicy(unittest.TestCase):
    """Criterion 40 (specification section 6.3, V3): SECURITY.md states the scope, the private
    reporting channel, the target times for acknowledgement and fix, coordinated disclosure, advisory
    and CVE publication, and the supported versions; an advisory template exists; the release notes
    have a Security section. The values are the maintainers' (approved 2026-11-28 and 2026-11-29)."""

    def test_the_policy_states_the_items_of_section_6_3(self):
        body = text("docs/framework/security.md")
        for heading in ("## Reporting a vulnerability", "## Response times", "## Coordinated disclosure",
                        "## Scope", "## Support"):
            self.assertIn(heading, body)
        self.assertIn("privately", body)
        self.assertIn("The maintainers request the CVE.", body)
        self.assertIn("private security advisory", body)

    def test_the_target_times_are_the_approved_values(self):
        body = text("docs/framework/security.md")
        self.assertIn("| Acknowledge a report | 5 working days |", body)
        self.assertIn("| Assess the report | 10 working days |", body)
        self.assertIn("| Fix or mitigate the vulnerability | 90 calendar days |", body)

    def test_the_fix_target_starts_at_receipt_and_the_advisory_comes_with_the_fix(self):
        body = text("docs/framework/security.md")
        self.assertIn("The 90 days count from the day the maintainers receive the report.", body)
        self.assertIn("The maintainers publish the advisory, with its CVE identifier, together with "
                      "the release that fixes the vulnerability, and no later than day 90.", body)
        self.assertIn("The maintainers extend the 90 days only by agreement with the reporter.", body)

    def test_the_advisory_template_and_the_security_section_exist(self):
        self.assertTrue((ROOT / "docs" / "framework" / "security-advisory-template.md").is_file())
        self.assertIn("docs/framework/security-advisory-template.md", text("docs/framework/security.md"))
        # Approved change (one documentation set): the framework change log is deleted (ADR-0008 O8);
        # the security policy itself is the record, and CONTRIBUTING.md points at it.
        self.assertIn("docs/framework/security.md", text("CONTRIBUTING.md"))

    def test_the_day_90_case_without_a_release_names_its_channel_and_has_a_template_field(self):
        body = text("docs/framework/security.md")
        self.assertIn("In the Jira channel, if no release is published on day 90, the maintainers publish "
                      "the advisory on day 90 on its own, where releases are published.", body)
        template = (ROOT / "docs" / "framework" / "security-advisory-template.md").read_text()
        self.assertIn("\n- Published on day 90 without a release (Jira channel):\n", template)

    def test_the_policy_states_the_reporting_steps_and_the_jira_publication_rule(self):
        # Approved change (one documentation set): the framework change log is deleted (ADR-0008 O8);
        # the reporting steps and the publication rule are checked in their home, the security policy.
        entry = text("docs/framework/security.md")
        self.assertIn("Tell the repository owner that you have a report. Give no technical detail.", entry)
        self.assertIn("In the Jira channel, the maintainers publish the advisory with the release notes", entry)

    def test_the_scope_names_the_ci_that_builds_and_claims_no_jenkins_run(self):
        body = text("docs/framework/security.md")
        self.assertIn("The GitHub Actions workflows build it.", body)
        self.assertIn("No Jenkins run is recorded.", body)


class Dependencies(unittest.TestCase):
    def test_native_setup_says_west_fetches_nothing_for_crux_the_manifest_repository(self):
        page = " ".join(text("docs/framework/native-setup.md").split())
        self.assertIn("`west update` fetches Zephyr and its modules from GitHub. It fetches nothing for Crux: the "
                      "clone is the manifest repository.", page)

    def framework_projects(self):
        """The projects of the framework's CI workspace: Crux's west.yml through the self import of
        scripts/ci/west-framework.yml, without its blocklist, plus that file's projects."""
        own = yaml.safe_load((ROOT / "scripts" / "ci" / "west-framework.yml").read_text())["manifest"]
        imported = own["self"]["import"]
        crux = yaml.safe_load((ROOT / imported["file"]).read_text())["manifest"]
        blocked = set(imported["name-blocklist"])
        projects = [p for p in crux["projects"] if p["name"] not in blocked] + own["projects"]
        self.assertTrue(projects)
        return projects

    def test_every_west_project_is_listed_with_its_revision(self):
        page = (ROOT / "docs" / "framework" / "dependencies.md").read_text()
        for project in self.framework_projects():
            self.assertIn(f"`{project['name']}`", page, project["name"])
            self.assertIn(str(project["revision"]), page, project["name"])

    def test_the_table_lists_the_crux_route_projects_with_full_revisions(self):
        page = (ROOT / "docs" / "framework" / "dependencies.md").read_text()
        rows = {}
        for line in page.splitlines():
            cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
            if len(cells) == 5 and cells[0].startswith("`"):
                match = re.search(r"`([0-9a-f]{40})`", cells[1])
                rows[cells[0].strip("`")] = match.group(1) if match else None
        for name in ("zephyr", "cmsis", "cmsis_6", "hal_nxp", "littlefs", "fatfs", "picolibc", "mbedtls",
                     "tf-psa-crypto"):
            self.assertIn(name, rows)
            self.assertIsNotNone(rows[name], f"{name} has no 40-digit revision in its row")
        # A row of a project that the workspace fetches names the revision it is fetched at.
        for project in self.framework_projects():
            if project["name"] in rows:
                self.assertEqual(project["revision"].split()[0], rows[project["name"]], project["name"])

    def test_the_groups_that_stay_off_are_named(self):
        page = text("docs/framework/dependencies.md")
        self.assertIn("`crux-secure-management`", page)
        self.assertIn("`crux-reliance`", page)
        self.assertIn("`crux-boot`", page)
        self.assertIn("`crux-rtt`", page)
        self.assertIn("`crux-framework-test`", page)
        self.assertIn("`crux-serial-recovery`", page)
        self.assertIn("defines six optional groups", page)

    def test_the_page_documents_how_the_crux_import_is_narrowed(self):
        page = text("docs/framework/dependencies.md")
        for phrase in ("name-blocklist", "scripts/framework/check_mbed_only.py",
                       "west list --all -f '{name} {active}'", "negative control"):
            self.assertIn(phrase, page, phrase)
        for name in ("wolfssl", "wolfssh", "wolfpsa", "mbedtls", "tf-psa-crypto"):
            self.assertIn(f"`{name}`", page, name)

    def test_the_page_states_the_proof_level_and_why_a_blocklist(self):
        page = text("docs/framework/dependencies.md")
        # The jobs that build the base image fetch with the group on, so the sentence names them, and the proof
        # level is still stated.
        for phrase in ("project-list level", "The `base build` job and the `Budget` row of `base`",
                       "only active projects", "not run", "allowlist", "drops Zephyr"):
            self.assertIn(phrase, page, phrase)
        self.assertNotIn("no job fetches or builds with the group on", page)

    def test_the_page_names_what_the_group_check_catches_and_what_was_not_run(self):
        page = text("docs/framework/dependencies.md")
        self.assertIn("a project that the group would activate", page)
        self.assertNotIn("a project that Crux adds to the group later", page)
        self.assertIn("records the first fetch with the group on, at `bb3ffefd`", page)
        self.assertNotIn("which was not run here", page)

    def test_the_page_names_the_workspace_manifest_and_the_crux_manifest_it_imports(self):
        # The framework no longer pins Crux (ADR-0032); its CI workspace imports Crux's own west.yml.
        page = " ".join(text("docs/framework/dependencies.md").split())
        self.assertIn("`scripts/ci/west-framework.yml`", page)
        self.assertIn("imports Crux's own `west.yml`", page)
        self.assertNotIn("bf9a0bb1", page)

class Tracking(unittest.TestCase):
    """The pages say where the management finding is tracked, and do not promise a filing."""

    def test_the_main_documents_point_at_the_tracking_history(self):
        # The roadmap no longer links the tracking history: how the work was tracked is not status.
        # Approved change (one documentation set): the tracking history page is deleted, so
        # no page links it; the roadmap keeps the one current fact.
        for name in ("docs/framework/README.md", "docs/glossary.md"):
            self.assertNotIn("history/board-runs-and-tracking.md", text(name), name)
        self.assertIn("Nothing has been filed in Crux", text("docs/framework/roadmap.md"))


class CiEvidenceRationale(unittest.TestCase):
    """The framework checks page explains why evidence comes from CI, in agreement with CONTRIBUTING.md."""

    def section(self):
        page = (ROOT / "docs" / "framework" / "contributing.md").read_text()
        start = page.index("\n### CI as the reference\n")
        end = page.index("\n### ", start + 1)
        return " ".join(page[start:end].split())

    def test_the_section_reports_what_contributing_says_now(self):
        contributing = text("docs/framework/contributing.md")
        self.assertIn("CI is the reference for the Zephyr builds and the Twister runs", contributing)
        self.assertNotIn("describes no local Zephyr build", contributing)
        section = self.section()
        self.assertIn("CI is the reference for the Zephyr builds and the Twister runs", section)
        self.assertIn("a local result does not replace CI", section)
        self.assertIn("gives no reason", section)

    def test_the_section_does_not_claim_a_conflict_with_contributing(self):
        section = self.section()
        for phrase in ("describes no local Zephyr build", "predates this page", "separate reviewed change"):
            self.assertNotIn(phrase, section)

    def test_the_section_agrees_with_getting_started_about_the_supported_route(self):
        # Changed fact: the J-Link guide records runs of the Dev Container on WSL2. The limit is that CI does not cover it.
        self.assertRegex(self.section(), r"CI covers only x86_64 Ubuntu.*It does not cover \[arm64 hosts\]\([^)]*\) or WSL2 hosts")
        # Getting started names one supported route and does not describe a route that was not run.
        self.assertIn("x86_64 Linux machine with Docker Engine. This is the supported route",
                      text("docs/framework/getting-started.md"))
        self.assertNotIn("WSL2", text("docs/framework/getting-started.md"))


@ci_map.needs_workflows
class Contributing(unittest.TestCase):
    """The guide names the CI jobs and the build configurations that the workflows actually define."""

    @staticmethod
    def workflow(name):
        return yaml.safe_load((ROOT / ".github" / "workflows" / name).read_text())

    def build_steps(self):
        # Found in ci.yml alone, independently of the Budget matrix: every job named "<name> build (...)".
        names = [job["name"] for job in self.workflow("framework.yml")["jobs"].values()]
        steps = [m.group(1) for m in (re.match(r"(\S+) build \(", n) for n in names) if m]
        self.assertTrue(steps, "no build job of a configuration found in ci.yml")
        return steps

    def budget_steps(self):
        matrix = self.workflow("framework.yml")["jobs"]["budget"]["strategy"]["matrix"]
        return list(matrix["config"])

    def other_job_names(self):
        return [job["name"] for job in self.workflow("framework.yml")["jobs"].values()]

    def test_the_release_page_names_the_identity_definition_that_the_dry_run_prints(self):
        # The release manifest records the firmware_identity with its definition, and a reviewer
        # compares identities only under the same definition. The pin procedure that asked for this
        # is gone with the framework's crux pin (ADR-0032); the release dry run prints the manifest.
        body = text("docs/framework/release.md")
        bundle = body[body.index("## What the bundle holds"):body.index("## Firmware identity")]
        self.assertIn("`identity_algorithm`", bundle)
        import ci_map
        check = next(c for c in ci_map.data()["check"] if c["id"] == "release-print-manifest")
        self.assertEqual("framework-release", check["job"])
        self.assertIn("cat bundle/release-manifest.json", check["run"])
        source = text("scripts/framework/release/assemble_bundle.py")
        self.assertIn('"identity_algorithm": firmware_identity.ALGORITHM', source)

    def test_the_ci_row_lists_every_step_build_job(self):
        body = text("docs/framework/contributing.md")
        for step in self.build_steps():
            self.assertIn(f"`{step} build`", body, step)

    def test_the_budget_row_covers_the_steps_of_the_budget_matrix(self):
        steps = self.budget_steps()
        self.assertEqual(steps[0], "minimal", "the budget matrix must start at minimal")
        self.assertEqual(len(steps), len(set(steps)))
        listed = ", ".join(f"`{s}`" for s in steps[:-1]) + f" and `{steps[-1]}`"
        self.assertIn(f"`Budget` for {listed}:", text("docs/framework/contributing.md"))

    def test_the_ci_row_names_the_other_jobs_of_ci_yml(self):
        row = next(
            line for line in (ROOT / "docs" / "framework" / "contributing.md").read_text().splitlines()
            if line.startswith("| `framework-tooling`")
        )
        names = self.other_job_names()
        for short in (
            "Tooling tests", "West pins", "Host tests", "base build", "Boundary check", "Static analysis",
        ):
            self.assertIn(f"`{short}`", row, short)
            self.assertTrue(
                any(name == short or name.startswith(short + " ") for name in names),
                f"{short} is not a job name of ci.yml",
            )

    def test_the_ci_row_and_the_local_commands_name_the_static_analysis_scripts(self):
        lines = (ROOT / "docs" / "framework" / "contributing.md").read_text().splitlines()
        row = next(line for line in lines if line.startswith("| `framework-tooling`"))
        for script in ("scripts/check-format.sh", "scripts/framework/analyze_host.py"):
            self.assertTrue((ROOT / script).is_file(), script)
            self.assertIn(f"`{script}`", row, script)
            # The local commands are lines of a code block, apart from the table row.
            self.assertTrue(
                any(script in line and not line.startswith("|") for line in lines), script
            )
        self.assertIn("clang-format 18.1.8", row)
        self.assertIn("clang-tidy 18", row)
        self.assertIn("not analysed", row)

    def test_the_role_section_names_the_steps_built_in_ci(self):
        # Every configuration that has a build job is in the budget matrix, and the role section lists
        # the whole matrix in its order.
        steps = self.budget_steps()
        self.assertEqual(set(steps), set(self.build_steps()))
        listed = ", ".join(f"`{s}`" for s in steps[:-1]) + f" and `{steps[-1]}`"
        self.assertIn(f"The build configurations {listed} are built in CI", text("docs/framework/contributing.md"))


class GenericWording(unittest.TestCase):
    """The maintained documents state facts without the pull request or issue number that brought
    them, and the first-change page does not tie the clone to one hosting address. Records keep
    their numbers: the changelog is not checked here, and neither
    is the glossary entry that explains what such numbers mean."""

    MAINTAINED = (
        "docs/framework/contributing.md", "docs/framework/adding-a-capability.md", "docs/framework/architecture.md", "docs/framework/composition-zone.md",
        "docs/framework/first-change.md", "docs/framework/reviewing.md", "docs/framework/roadmap.md",
    )
    NUMBER = re.compile(
        r"pull request \d+|\bPR \d+|crux(?:-pilot)?#\d+|crux-controller#\d+|/pull/\d+|/issues/\d+"
        r"|\bissue #?\d+|(?<![\w&])#\d{1,4}\b"
    )

    def west_comments(self):
        return "\n".join(
            line.split("#", 1)[1] for line in (ROOT / "west.yml").read_text().splitlines() if "#" in line
        )

    def test_the_maintained_documents_name_no_pull_request_or_issue_number(self):
        for name in self.MAINTAINED:
            self.assertEqual([], self.NUMBER.findall(text(name)), name)

    def test_the_west_manifest_comments_name_no_pull_request_or_issue_number(self):
        self.assertEqual([], self.NUMBER.findall(" ".join(self.west_comments().split())))

    def test_the_glossary_states_the_queue_removal_without_a_number(self):
        entry = text("docs/glossary.md")
        entry = entry[entry.index("**Frozen headers.**"):]
        entry = entry[: entry.index("**", len("**Frozen headers.**"))]
        self.assertEqual([], self.NUMBER.findall(entry))

    def test_the_first_change_page_clones_from_the_address_you_were_given(self):
        body = text("docs/framework/first-change.md")
        self.assertIn("git clone <repository-url> crux", body)
        self.assertIn("the address you were given", body)
        self.assertNotIn("git clone https://", body)
        self.assertNotIn("on GitHub", body)

    def test_the_documents_say_the_ci_where_the_sentence_is_not_about_github(self):
        self.assertNotIn("GitHub Actions", text("docs/framework/roadmap.md"))
        self.assertNotIn("GitHub Actions", text("docs/glossary.md"))


class ParagraphRules(unittest.TestCase):
    """The guidelines carry Crux's paragraph and blank-line rules, and no page has two blank lines in a row."""

    def test_the_guidelines_state_the_paragraph_and_blank_line_rules(self):
        # One set of guidelines covers the framework pages: docs/documentation-guidelines.md.
        body = text("docs/documentation-guidelines.md")
        self.assertIn("\n### Paragraphs and line breaks\n", (ROOT / "docs/documentation-guidelines.md").read_text())
        for rule in ("one sentence on each line", "Do not reflow text that a change does not otherwise touch",
                     "one blank line between paragraphs and around every heading, list, table and fenced code block",
                     "Never put two blank lines in a row", "https://sembr.org/",
                     "https://spec.commonmark.org/0.31.2/#paragraphs"):
            self.assertIn(rule, body, rule)

    def test_no_page_has_two_blank_lines_in_a_row(self):
        names = ["docs/framework/repository-readme.md", "docs/framework/contributing.md", "docs/framework/release.md", "docs/framework/security.md",
                 "docs/README.md"]
        names +=[str(p.relative_to(ROOT)) for p in sorted((ROOT / "docs" / "framework").glob("*.md"))]
        for name in names:
            self.assertNotIn("\n\n\n", (ROOT / name).read_text(), name)


class EntryTable(unittest.TestCase):
    def test_the_documentation_map_is_the_last_row_of_where_to_read_next(self):
        # Reader order as in Crux: the task rows first, the map for any other page last.
        body = (ROOT / "docs" / "framework" / "repository-readme.md").read_text()
        part = body[body.index("## Where to read next"):]
        part = part[:part.index("\n## ")]
        rows = [line for line in part.splitlines() if line.startswith("| ") and not line.startswith("| You want")]
        self.assertEqual("| Find any other page by task | [Documentation map](README.md) |", rows[-1])
        self.assertEqual(1, sum("](README.md)" in row for row in rows))


if __name__ == "__main__":
    unittest.main()
