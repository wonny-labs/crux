"""One documentation set for Crux and its framework (ADR-0032 follow-up 6).

These tests pin the owner decisions for the documentation clean-up: one rulebook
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
        # Seven Crux workflows upload check reports, logs, screenshots and the web client SBOM; only the framework workflows upload nothing.
        # A sentence about workflows that upload nothing must say that it means the framework workflows.
        claim = re.compile(r"(?i)\bno workflow\b[^.;]*\bupload|\bif (?:a|one) (?:workflow )?starts to\b|\bif a workflow uploads\b")
        for page in ("CONTRIBUTING.md", "docs/framework/contributing.md", "docs/framework/release.md",
                     "docs/framework/adding-a-capability.md", "docs/framework/design/controller-framework-spec.md"):
            for sentence in re.split(r"(?<=[.;])\s", flat(page)):
                if claim.search(sentence):
                    self.assertRegex(sentence, r"framework(?: workflows|-\*\.yml)", f"{page}: {sentence}")


class ReleaseNotesNotChangeLog(unittest.TestCase):
    def test_the_framework_change_log_is_gone(self):
        self.assertFalse((REPO / "docs/framework/changelog.md").exists())

    def test_no_page_asks_for_a_change_log_entry(self):
        self.assertNotRegex(flat("docs/framework/release.md"), r"CHANGELOG")
        self.assertNotIn("changelog.md", flat("docs/framework/README.md"))


# The records that docs/history/ keeps: owner approvals, run records and superseded proposals. A copy of
# an earlier page version does not belong here; Git keeps those.
KEPT_HISTORY = {
    "README.md", "adr-0001-record.md", "adr-0002-record.md", "adr-0003-record.md", "adr-0005-record.md",
    "adr-0032-record.md", "component-readiness-record.md", "execution-contract-proposal.md",
    "execution-validation.md", "management-in-a-product-record.md", "rt1060-bench-freeze-and-capture-record.md",
    "secure-boot-first-bench-session-notes.md", "secure-boot-product-board-handoff.md",
    "secure-boot-verification-ladder-record.md", "secure-management-board-test-procedure.md",
}
# Top-level pages with a historical status line that stay: protected scripts or tests name them.
KEPT_HISTORICAL_PAGES = {"docs/flash-safety-poc.md", "docs/messaging-validation.md", "docs/physical-verification-plan.md"}
REMOVED = (
    "docs/nvs-capacity-investigation.md",
    "docs/nvs-startup-read-investigation.md",
    "docs/plans/codex-start-instructions.md",
    "docs/framework/findings/file-binding-has-no-public-header.md",
    "docs/framework/history/board-runs-and-tracking.md",
)
# Paths of removed record pages whose names carry retired project wording, stored as SHA-256 of the
# repository-relative path so that this file does not repeat those names.
REMOVED_PATH_HASHES = {
    "0a260cba061de2d8286377e84f0874a5c898fa4d3140973e92872abf5760a9be",
    "14d9b6c205675db336bd915dd905473db4ef11f08c3ed92c59466e9ecc3bea07",
    "42858443ae9b5c1c8bfc5db5a5c41d2b0389ba0bb9473976264ec94646690c86",
    "50ac4d37b86d75a336113125df6f9af0faa138fb0cd502458b82069fb79493d8",
    "52911e26b003618ee1764c03863d0af04e1fb78fb1aaf834e643c77b94a4a18b",
    "6f2d3059631eb3bd231070a744a77506f2b5a54e931ed0daa2694d6f9675bbdf",
    "78948d6086180036a43c0e459a77ef7b62edaaa00af1f52a031ca7c3b975691a",
    "aa30eb4af7f62967b1dca19bcbd5d0c6b687161ddd48ab0873369509ba476525",
}
# Protected records that keep their text unchanged (AGENTS.md, "Protected paths").
FROZEN = ("docs/evidence/", "docs/baseline.md", "docs/implementation-status.md")
PERMALINK = re.compile(r"\[([^\]]*)\]\(https://github\.com/wonny-labs/crux/blob/[0-9a-f]{7,40}/([^)#]+)[^)]*\)")


def tracked_markdown():
    import subprocess
    names = subprocess.check_output(["git", "-C", str(REPO), "ls-files", "*.md"], text=True).split()
    return [n for n in names if not n.startswith(FROZEN) and (REPO / n).is_file()]


class NoHistoryCopies(unittest.TestCase):
    def test_the_history_folder_keeps_only_records(self):
        self.assertEqual(KEPT_HISTORY, {p.name for p in (REPO / "docs/history").glob("*.md")})

    def test_no_top_level_page_is_a_historical_record(self):
        historical = set()
        for page in (REPO / "docs").glob("*.md"):
            head = "\n".join(page.read_text(encoding="utf-8").splitlines()[:6])
            if re.search(r"(?i)status:?\**:? *\**historical", head):
                historical.add(page.relative_to(REPO).as_posix())
        self.assertEqual(KEPT_HISTORICAL_PAGES, historical)

    def test_no_top_level_page_is_named_after_a_tracking_number(self):
        names = [p.name for p in (REPO / "docs").glob("*.md") if re.search(r"(^|-)m\d+(-|\.md$)", p.name)]
        self.assertEqual([], names)

    def test_no_removed_record_page_is_back(self):
        import hashlib
        back = [p.relative_to(REPO).as_posix() for p in (REPO / "docs").rglob("*.md")
                if hashlib.sha256(p.relative_to(REPO).as_posix().encode()).hexdigest() in REMOVED_PATH_HASHES]
        self.assertEqual([], back)

    def test_the_removed_pages_are_gone(self):
        for path in REMOVED:
            self.assertFalse((REPO / path).exists(), path)

    def test_the_link_policy_excludes_only_paths_that_exist(self):
        for path in re.findall(r'(?m)^path = "([^"]+)"', read("doc-links.toml")):
            self.assertTrue((REPO / path).exists(), path)
        self.assertNotIn("byte-identical", read("doc-links.toml"))

    def test_a_reader_page_states_facts_instead_of_linking_removed_pages(self):
        # One permalink to a removed page stays: the record that holds the firmware identities and limits
        # of the integrated board runs, linked once from the image it qualifies.
        # Research notes cite their sources at a named commit, and historical pages keep their links.
        found = []
        for name in tracked_markdown():
            if name.startswith("docs/research/") or name in KEPT_HISTORICAL_PAGES:
                continue
            for text, target in PERMALINK.findall(read(name)):
                if not (REPO / target).exists():
                    found.append((name, text))
        self.assertEqual([("tests/board_images/integration_probe/README.md", "integrated board-run record")], found)

    def test_the_history_index_lists_only_paths_that_exist(self):
        for name in re.findall(r"(?m)^\| \[?`([^`]+)`", read("docs/history/README.md")):
            self.assertTrue((REPO / "docs/history" / name).exists() or (REPO / "docs" / name).exists(), name)

    def test_the_adr_0032_status_line_is_short_and_english(self):
        status = next(line for line in read("docs/decisions/0032-one-repository-for-crux-and-its-framework.md").splitlines()
                      if line.startswith("Status:"))
        self.assertNotRegex(status, r"[가-힣]")
        self.assertTrue(status.startswith("Status: **Accepted**"), status)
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
