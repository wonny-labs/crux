"""One documentation set for Crux and its framework (ADR-0032 follow-up 6).

These tests pin the owner decisions of 2 December 2026 for the documentation clean-up: one rulebook
(CONTRIBUTING.md), the merge method that the repository uses, release notes instead of a change log
(ADR-0008 O8), no copies of history in the maintained tree, and the guides that a newcomer needs.
"""

import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]


def read(path):
    return (REPO / path).read_text(encoding="utf-8")


def flat(path):
    return " ".join(read(path).split())


def headings(path):
    return re.findall(r"(?m)^#{1,6} (.+)$", read(path))


def section(path, heading):
    text = read(path)
    start = text.index(f"\n{heading}\n")
    level = heading.split(" ", 1)[0]
    rest = text[start + len(heading) + 2:]
    end = re.search(rf"(?m)^#{{1,{len(level)}}} ", rest)
    return " ".join((rest[:end.start()] if end else rest).split())


class OneRulebook(unittest.TestCase):
    def test_contributing_states_the_merge_method_in_use(self):
        body = flat("CONTRIBUTING.md")
        self.assertIn("Merge a reviewed pull request with a merge commit", body)
        self.assertNotIn("Squash-merge", body)
        self.assertNotRegex(body, r"(?i)preferred merge method")

    def test_contributing_holds_the_framework_rules(self):
        body = flat("CONTRIBUTING.md")
        self.assertIn("## The framework", read("CONTRIBUTING.md"))
        self.assertIn("`framework/include/crux/`", body)
        self.assertIn("`framework/test/include/crux/`", body)
        self.assertIn("There is no exception, waiver or per-file opt-out", body)
        self.assertIn("Extend a check rather than loosen it.", body)
        self.assertIn("A limit in `tests/framework/fixture/image/budgets/limits.json` is not changed in the same pull request", body)

    def test_contributing_holds_the_content_release_and_security_rules(self):
        names = headings("CONTRIBUTING.md")
        for name in ("Content rules", "Versions and releases", "Security and licence"):
            self.assertIn(name, names)
        body = flat("CONTRIBUTING.md")
        self.assertIn("ADR-0008", body)
        self.assertIn("Release notes per tag replace a change log", body)
        self.assertIn("docs/framework/security.md", body)

    def test_the_framework_page_is_a_checks_reference_not_a_second_rulebook(self):
        names = headings("docs/framework/contributing.md")
        self.assertEqual("Framework checks", names[0])
        for gone in ("Changing behaviour", "Documentation", "Content rules",
                     "Versions, releases and tags", "Security and licence"):
            self.assertNotIn(gone, names)
        body = flat("docs/framework/contributing.md")
        self.assertNotIn("the history of `main` uses merge commits", body)
        self.assertNotRegex(body, r"(?i)changelog")
        # Pages that other changes own still link these anchors.
        for kept in ("The boundary", "Build and test", "CI tiers", "The workspace manifest",
                     "Static analysis and coding standard", "Commits and pull requests", "Review"):
            self.assertIn(kept, names)

    def test_no_workflow_claim_is_false(self):
        self.assertNotIn("No workflow uploads an artefact", flat("docs/framework/contributing.md"))
        self.assertNotIn("No workflow uploads an artefact", flat("CONTRIBUTING.md"))


class ReleaseNotesNotChangeLog(unittest.TestCase):
    def test_the_framework_change_log_is_gone(self):
        self.assertFalse((REPO / "docs/framework/changelog.md").exists())

    def test_no_page_asks_for_a_change_log_entry(self):
        self.assertNotRegex(flat("docs/framework/release.md"), r"CHANGELOG")
        self.assertNotIn("changelog.md", flat("docs/framework/README.md"))


DELETED = (
    "docs/history/pilot-readme.md",
    "docs/history/pilot-docs-index.md",
    "docs/history/restructure-edited-lines.md",
    "docs/history/tests-readme-before-trim.md",
    "docs/history/tests-readmes-before-trim.md",
    "docs/history/patches-web-readmes-before-trim.md",
    "docs/m2-physical-verification.md",
    "docs/m3-validation.md",
    "docs/m5-pilot-validation-plan.md",
    "docs/platform-m1-readiness.md",
    "docs/storage-pilot-software-handoff.md",
    "docs/nvs-capacity-investigation.md",
    "docs/nvs-startup-read-investigation.md",
    "docs/execution-profile.md",
    "docs/plans/codex-start-instructions.md",
    "docs/framework/findings/file-binding-has-no-public-header.md",
    "docs/framework/history/board-runs-and-tracking.md",
)


class NoHistoryCopies(unittest.TestCase):
    def test_the_deleted_pages_are_gone(self):
        for path in DELETED:
            self.assertFalse((REPO / path).exists(), path)

    def test_the_link_policy_names_no_deleted_path(self):
        policy = read("doc-links.toml")
        for path in ("docs/m3-validation.md", "docs/framework/changelog.md", "byte-identical"):
            self.assertNotIn(path, policy)

    def test_the_adr_0032_status_line_is_short_and_english(self):
        status = next(line for line in read("docs/decisions/0032-one-repository-for-crux-and-its-framework.md").splitlines()
                      if line.startswith("Status:"))
        self.assertNotRegex(status, r"[가-힣]")
        self.assertIn("1 December 2026", status)
        self.assertIn("history/adr-0032-record.md", status)
        record = read("docs/history/adr-0032-record.md")
        self.assertIn("나머지는 모두 동의하는데", record)
        self.assertIn("모두 확정", record)


class Guides(unittest.TestCase):
    def test_the_documentation_map_has_a_framework_section_and_the_reporting_route(self):
        names = headings("docs/README.md")
        self.assertIn("Build a product with the framework", names)
        body = flat("docs/README.md")
        self.assertIn("(framework/README.md)", body)
        self.assertIn("(framework/security.md)", body)
        self.assertNotIn("no recorded route for reporting a vulnerability", body)

    def test_adding_a_component_is_a_linked_how_to(self):
        self.assertTrue((REPO / "docs/adding-a-component.md").is_file())
        self.assertIn("(adding-a-component.md)", flat("docs/README.md"))
        body = flat("docs/adding-a-component.md")
        for step in ("components/<name>/include/crux/", "crux::<name>", "naming registry",
                     "scripts/check-dependencies.sh", "component-readiness.md"):
            self.assertIn(step, body)

    def test_the_test_guide_is_a_short_how_to_with_a_reference_page(self):
        guide = read("tests/README.md")
        self.assertLessEqual(len(guide.splitlines()), 120)
        self.assertIn("Run one test", headings("tests/README.md"))
        run_one = section("tests/README.md", "## Run one test")
        for command in ("ctest --preset", "-R", "python3 -m unittest", "west twister", "-T"):
            self.assertIn(command, run_one)
        self.assertIn("(suites.md)", " ".join(guide.split()))
        self.assertTrue((REPO / "tests/suites.md").is_file())

    def test_the_architecture_states_what_exists_without_inventing_names(self):
        body = section("docs/architecture.md", "### Applications")
        self.assertIn("No application exists", body)
        self.assertIn("M8", body)
        self.assertNotIn("The two named applications", body)
        self.assertNotIn("| `io_controller` |", body)


if __name__ == "__main__":
    unittest.main()
