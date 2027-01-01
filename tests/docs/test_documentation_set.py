"""One documentation set for Crux and its framework (ADR-0032 follow-up 6).

These tests pin the owner decisions for the documentation clean-up: one rulebook
(CONTRIBUTING.md), the merge method that the repository uses, release notes instead of a change log
(ADR-0008 O8), no copies of history in the maintained tree, and the guides that a newcomer needs.
"""

import os
import re
import tomllib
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
                     "docs/framework/adding-a-capability.md", "docs/framework/design/framework-spec.md"):
            for sentence in re.split(r"(?<=[.;])\s", flat(page)):
                if claim.search(sentence):
                    self.assertRegex(sentence, r"framework(?: workflows|-\*\.yml)", f"{page}: {sentence}")


class TemplateCheckTier(unittest.TestCase):
    """The application template built through its own manifest runs on native_sim in the full tier."""

    def test_the_template_job_runs_in_the_full_tier(self):
        checks = [check for check in tomllib.loads(read("scripts/ci/checks.toml"))["check"]
                  if check["job"] == "framework-template"]
        self.assertTrue(checks)
        for check in checks:
            with self.subTest(check=check["id"]):
                self.assertIn("full", check.get("tiers", ["full"]))
                # The default scope code skips a documentation-only change, which the pages must say.
                self.assertEqual("code", check.get("scope", "code"))

    def test_the_pages_say_a_documentation_only_change_skips_the_template_job(self):
        for page, claim in (("docs/component-readiness.md", "every ready pull request"),
                            ("docs/ci.md", "every ready pull request"),
                            ("docs/product-composition.md", "every ready pull request")):
            for sentence in re.split(r"(?<=[.;|])\s", flat(page)):
                if claim in sentence and "template" in sentence:
                    with self.subTest(page=page):
                        self.assertIn("not documentation-only", sentence)

    def test_the_framework_pages_do_not_say_the_template_check_runs_on_every_change(self):
        for page in ("docs/framework/dependencies.md", "docs/framework/architecture.md", "docs/framework/contributing.md",
                     "docs/framework/design/framework.md"):
            for sentence in re.split(r"(?<=[.|])\s", flat(page)):
                if "every change" in sentence and "template" in sentence:
                    with self.subTest(page=page, sentence=sentence):
                        self.assertIn("documentation-only", sentence)

    def test_component_readiness_does_not_call_the_template_build_nightly_only(self):
        row = next(line for line in read("docs/component-readiness.md").splitlines()
                   if line.startswith("| Application template `templates/product` |"))
        self.assertNotIn("nightly only", row)
        self.assertNotIn("`tests/framework/template/run.sh`, nightly;", row)

    def test_the_test_foundation_page_does_not_call_the_manifest_route_unrun_on_native_sim(self):
        self.assertNotIn("not a `native_sim` run", flat("docs/test-foundation-proposal.md"))


class ReleaseNotesNotChangeLog(unittest.TestCase):
    def test_the_framework_change_log_is_gone(self):
        self.assertFalse((REPO / "docs/framework/changelog.md").exists())

    def test_no_page_asks_for_a_change_log_entry(self):
        self.assertNotRegex(flat("docs/framework/release.md"), r"CHANGELOG")
        self.assertNotIn("changelog.md", flat("docs/framework/README.md"))


# The records that docs/history/ keeps: the drafting and approval records of five decision records, which the
# convention in docs/decisions/README.md places there. A copy of an earlier page version, a superseded
# proposal or a run note does not belong here; Git keeps those.
KEPT_HISTORY = {
    "README.md", "adr-0001-record.md", "adr-0002-record.md", "adr-0003-record.md", "adr-0005-record.md",
    "adr-0032-record.md",
}
# Top-level pages with a historical status line that stay: protected scripts or tests name them.
KEPT_HISTORICAL_PAGES = {"docs/flash-safety-poc.md", "docs/messaging-validation.md", "docs/physical-verification-plan.md"}
REMOVED = (
    "docs/nvs-capacity-investigation.md",
    "docs/nvs-startup-read-investigation.md",
    "docs/plans/codex-start-instructions.md",
    "docs/framework/findings/file-binding-has-no-public-header.md",
    "docs/framework/history/board-runs-and-tracking.md",
    # The framework's findings notes and setup-check history, and the history copies and run notes (owner
    # decision of 2 December 2026). Git keeps their text.
    "docs/framework/findings",
    "docs/framework/history",
    "docs/history/component-readiness-record.md",
    "docs/history/execution-contract-proposal.md",
    "docs/history/execution-validation.md",
    "docs/history/management-in-a-product-record.md",
    "docs/history/rt1060-bench-freeze-and-capture-record.md",
    "docs/history/secure-boot-first-bench-session-notes.md",
    "docs/history/secure-boot-product-board-handoff.md",
    "docs/history/secure-boot-verification-ladder-record.md",
    "docs/history/secure-management-board-test-procedure.md",
)
# The two board records of the framework moved unchanged to docs/evidence/framework/: the Git blob of each must
# stay the one it had at d2440ff0 under docs/framework/findings/.
MOVED_BOARD_RECORDS = {
    "docs/evidence/framework/s2-first-board-run.md": "8b1ce34a02532376a97c6ef6847b183b53ebd768",
    "docs/evidence/framework/base-reset-buttons.md": "10caf7ea85077e3c6e82edad7e3ef89678e79e4e",
}
RELATIVE_LINK = re.compile(r"\[[^\]]*\]\(([^)\s#]+)(?:#[^)\s]*)?\)")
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

    def test_no_page_links_or_names_a_removed_record(self):
        # Reader pages state the fact that a removed record held instead of linking it or naming its folder.
        found = []
        for name in tracked_markdown():
            text = read(name)
            for target in RELATIVE_LINK.findall(text):
                if re.match(r"[a-z]+:", target):
                    continue
                resolved = ((REPO / name).parent / target).resolve()
                try:
                    path = resolved.relative_to(REPO).as_posix()
                except ValueError:
                    continue
                if any(path == r or path.startswith(r + "/") for r in REMOVED):
                    found.append((name, target))
            for folder in ("docs/framework/findings", "docs/framework/history"):
                if folder in text:
                    found.append((name, folder))
        self.assertEqual([], found)

    def test_the_history_index_names_only_the_decision_records(self):
        index = read("docs/history/README.md")
        listed = set(re.findall(r"\]\(([a-z0-9-]+\.md)\)", index))
        self.assertEqual(KEPT_HISTORY - {"README.md"}, listed)
        self.assertIn("(../decisions/README.md)", index)

    def test_the_adr_0032_status_line_is_short_and_english(self):
        status = next(line for line in read("docs/decisions/0032-one-repository-for-crux-and-its-framework.md").splitlines()
                      if line.startswith("Status:"))
        self.assertNotRegex(status, r"[가-힣]")
        self.assertTrue(status.startswith("Status: **Accepted**"), status)
        self.assertIn("history/adr-0032-record.md", status)
        record = read("docs/history/adr-0032-record.md")
        self.assertIn("나머지는 모두 동의하는데", record)
        self.assertIn("모두 확정", record)


class MovedBoardRecords(unittest.TestCase):
    """The board records of the base image and of the former net image are evidence: moved, not edited."""

    def test_each_record_keeps_its_original_git_blob(self):
        import subprocess
        for path, blob in MOVED_BOARD_RECORDS.items():
            got = subprocess.check_output(["git", "-C", str(REPO), "hash-object", path], text=True).strip()
            self.assertEqual(blob, got, path)

    def test_the_folder_readme_says_where_the_records_came_from_and_maps_the_step_id(self):
        body = flat("docs/evidence/framework/README.md")
        self.assertIn("docs/framework/findings/", body)
        self.assertIn("d2440ff0", body)
        self.assertRegex(body, r"S2[^.]*`net`")
        for name in ("s2-first-board-run.md", "base-reset-buttons.md"):
            self.assertIn(f"({name})", body)

    def test_the_rule_pages_link_the_moved_records(self):
        for page in ("docs/framework/roadmap.md", "docs/framework/board-bring-up.md", "docs/framework/contributing.md",
                     "docs/framework/reviewing.md"):
            self.assertIn("(../evidence/framework/s2-first-board-run.md)", read(page), page)


class FrozenEvidenceLinks(unittest.TestCase):
    """Frozen evidence keeps its text; a link to a removed page becomes a permalink (owner approval of 3 December 2026)."""

    M5 = "docs/evidence/m5-execution/README.md"
    OLD = "(../../history/execution-validation.md)"
    NEW = ("(https://github.com/wonny-labs/crux/blob/d2440ff0a64ecf6bfdf8ba36a9a98692d948f82b"
           "/docs/history/execution-validation.md)")
    # Git blob of the M5 page before the link change.
    M5_BLOB = "14dc110d93caf47e6b32af51a01b955e65b6e51f"

    def test_the_m5_report_link_is_a_permalink_to_the_last_commit_with_the_page(self):
        body = read(self.M5)
        self.assertIn(f"[the validation report]{self.NEW}", body)
        self.assertNotIn(self.OLD, body)

    def test_the_m5_page_changes_only_in_that_link(self):
        import subprocess
        original = read(self.M5).replace(self.NEW, self.OLD, 1)
        got = subprocess.run(["git", "-C", str(REPO), "hash-object", "--stdin"], input=original, text=True,
                             capture_output=True, check=True).stdout.strip()
        self.assertEqual(self.M5_BLOB, got)

    def test_no_frozen_page_links_a_removed_page(self):
        import subprocess
        names = subprocess.check_output(["git", "-C", str(REPO), "ls-files", *(f"{p}*.md" if p.endswith("/") else p
                                                                                for p in FROZEN)], text=True).split()
        found = []
        for name in names:
            for target in RELATIVE_LINK.findall(read(name)):
                if re.match(r"[a-z]+:", target):
                    continue
                path = os.path.relpath((REPO / name).parent / target, REPO).replace(os.sep, "/")
                if any(path == r or path.startswith(r + "/") for r in REMOVED):
                    found.append((name, target))
        self.assertEqual([], found)


class SecureBootOpenQuestions(unittest.TestCase):
    """The open questions of the first secure boot bench session live in the procedure itself."""

    HEADING = "## 10. Open questions for the first bench session"
    ANCHOR = "10-open-questions-for-the-first-bench-session"

    def test_the_procedure_holds_the_open_questions_as_section_10(self):
        self.assertIn(self.HEADING[3:], headings("docs/secure-boot-board-test-procedure.md"))
        body = section("docs/secure-boot-board-test-procedure.md", self.HEADING)
        self.assertIn("[#165](https://github.com/wonny-labs/crux/issues/165)", body)
        self.assertGreaterEqual(body.count("- [ ] "), 18)

    def test_the_procedure_and_the_bench_kit_link_section_10(self):
        procedure = read("docs/secure-boot-board-test-procedure.md")
        kit = read("docs/secure-boot-bench-session.md")
        self.assertGreaterEqual(procedure.count(f"](#{self.ANCHOR})"), 1)
        self.assertGreaterEqual(kit.count(f"](secure-boot-board-test-procedure.md#{self.ANCHOR})"), 1)
        for text in (procedure, kit):
            self.assertNotIn("bench-session-notes", text)


class BeforeYouShip(unittest.TestCase):
    # CRA and vulnerability review of 2026-12-06, item I3: one checklist that links the scattered
    # secure-by-default facts instead of repeating them, reachable from the documentation map.
    def test_the_release_guide_has_a_before_you_ship_checklist_that_links_each_fact(self):
        self.assertIn("Before you ship", headings("docs/product-release.md"))
        body = section("docs/product-release.md", "## Before you ship")
        for link in (
            "management-in-a-product.md#what-you-get-and-what-is-not-built",
            "secure-management-review.md#security-assumptions-of-a-product-composition",
            "secure-boot-and-update-review.md#8-threat-model-summary-and-assumptions",
            "boot-porting-rt1062.md#3-what-must-be-re-derived-or-measured-per-board",
            "boot-emmc-boot-path.md#what-stays-out",
            "rtt-development-console.md#check-that-a-release-image-has-no-rtt",
            "boot-emmc-boot-path.md#signing-key",
        ):
            self.assertIn(f"({link})", body)

    def test_the_documentation_map_links_the_checklist(self):
        self.assertIn("(product-release.md#before-you-ship)", flat("docs/README.md"))

    def test_the_map_says_a_private_reporting_route_is_not_confirmed(self):
        # The status must sit in the paragraph that links the policy, so that "not confirmed"
        # elsewhere on the map cannot satisfy this test. A list item counts as one paragraph.
        blocks = re.split(r"\n\s*\n|\n(?=- )", read("docs/README.md"))
        route = [" ".join(block.split()) for block in blocks if "(framework/security.md)" in block]
        self.assertTrue(any(re.search(r"not (?:yet )?confirmed", paragraph) for paragraph in route), route)


class Guides(unittest.TestCase):
    # Approved behaviour change (docs plan PR2): the map's framework section is named "Framework". Owner decision of
    # 2026-12-05 ("slim the map now"): the framework pages keep their own list, which the map links.
    def test_the_documentation_map_has_a_framework_section_and_the_reporting_route(self):
        names = headings("docs/README.md")
        self.assertIn("Framework", names)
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

    def test_the_test_guide_names_every_documentation_check_that_ci_runs(self):
        # The docs job runs the tests/docs suite as well as the link check, and the page checks
        # in tests/build run in the host-build-tests job, so a documentation change must find all of them here.
        docs_row = re.search(r"(?m)^\| Documentation \|.*$", read("tests/README.md")).group(0)
        self.assertIn("python3 scripts/check_docs.py", docs_row)
        self.assertIn("python3 -m unittest discover -s tests/docs", docs_row)
        self.assertIn("documentation-guidelines.md#checks", docs_row)

    def test_the_test_guide_calls_the_environment_linux(self):
        # Reader text says Linux; preset, script and test names keep "host" inside code spans.
        prose = re.sub(r"`[^`]*`", "", read("tests/README.md"))
        self.assertNotRegex(prose, r"\bHost\b")

    def test_the_architecture_states_what_exists_without_inventing_names(self):
        body = section("docs/architecture.md", "### Applications")
        self.assertIn("No application exists", body)
        self.assertNotIn("The two named applications", body)
        self.assertNotIn("| `io_controller` |", body)

    def test_the_architecture_opens_with_an_overview_diagram_and_both_starting_points(self):
        # A new product developer meets the concepts before the implementation detail.
        text = read("docs/architecture.md")
        self.assertEqual("Overview", re.findall(r"(?m)^## (.+)$", text)[0])
        start = text.index("\n## Overview\n")
        overview = text[start:text.index("\n## ", start + 1)]
        self.assertIn("```mermaid", overview)
        linked = {os.path.normpath(os.path.join("docs", t)) for t in RELATIVE_LINK.findall(overview)}
        for page in ("templates/product/README.md", "samples/core_product/README.md", "docs/choosing-an-api.md"):
            self.assertIn(page, linked)


class OneDocumentationRuleSet(unittest.TestCase):
    """One set of documentation guidelines and one glossary cover all of Crux, the framework included."""

    GUIDE = "docs/documentation-guidelines.md"

    def test_the_framework_pages_point_at_the_one_guideline_and_glossary(self):
        guide = read("docs/framework/documentation-guidelines.md")
        self.assertIn("](../documentation-guidelines.md)", guide)
        self.assertNotIn("| # | Test |", guide)
        self.assertLessEqual(len(guide.splitlines()), 10)
        glossary = read("docs/framework/glossary.md")
        self.assertIn("](../glossary.md)", glossary)
        self.assertNotIn("**Area words", glossary)
        # Pages that link these anchors keep working; each anchor points to the merged section.
        for heading in ("Product, platform and composition", "Framework and build configurations",
                        "Boundary and zones", "People and board procedures"):
            self.assertIn(f"\n## {heading}\n", glossary)
            slug = heading.lower().replace(",", "").replace(" ", "-")
            self.assertIn(f"](../glossary.md#{slug})", section("docs/framework/glossary.md", f"## {heading}"))
            self.assertIn(f"\n## {heading}\n", read("docs/glossary.md"))

    def test_contributing_names_the_one_guideline_and_the_merged_checks(self):
        body = flat("CONTRIBUTING.md")
        self.assertIn("](docs/documentation-guidelines.md)", body)
        self.assertIn("[glossary](docs/glossary.md)", body)
        self.assertIn("`tests/build/test_docs_page_types.py`", body)
        self.assertIn("`tests/docs/test_stable_anchors.py`", body)
        self.assertNotIn("tests/framework/tooling/test_docs_page_types.py", body)
        self.assertNotIn("docs/framework/documentation-guidelines.md", body)

    def test_the_glossary_keeps_the_profile_choice_of_https(self):
        entry = re.search(r"(?ms)^\*\*Profile\.\*\*.*?(?=\n\n|\Z)", read("docs/glossary.md")).group(0)
        self.assertIn("Mbed TLS", entry)
        self.assertIn("HTTPS", entry)

    def test_the_framework_specification_links_the_glossary_itself(self):
        spec = read("docs/framework/design/framework-spec.md")
        self.assertNotIn("](../glossary.md", spec)
        self.assertNotIn("`docs/framework/glossary.md`", spec)
        self.assertIn("](../../glossary.md", spec)

    def test_the_framework_map_describes_the_pointer_pages(self):
        rows = [line for line in read("docs/framework/README.md").splitlines() if line.startswith("| [")]
        for page, target in (("glossary.md", "../glossary.md"),
                             ("documentation-guidelines.md", "../documentation-guidelines.md")):
            row = next(r for r in rows if r.startswith(f"| [{page}]({page})"))
            self.assertIn(f"]({target})", row, row)

    def test_the_glossary_holds_the_framework_terms(self):
        body = read("docs/glossary.md")
        for entry in ("Platform", "Portable component", "Framework", "Area words `framework` and `app`",
                      "Composition", "Composition interface", "Frozen headers", "Provider", "Linux",
                      "`native_sim`", "EVKB", "Owner", "Decision codes", "Time Authority", "west"):
            self.assertRegex(body, rf"(?m)^\*\*{re.escape(entry)}\.\*\*", entry)
        # One entry per term.
        terms = re.findall(r"(?m)^\*\*(.+?)\.\*\*", body)
        self.assertEqual(sorted(set(terms)), sorted(terms))

    def test_the_guideline_covers_the_framework_pages(self):
        body = flat(self.GUIDE)
        self.assertIn("`docs/framework/`", body)
        for home in ("framework/roadmap.md", "evidence/framework/README.md", "framework/composition-zone.md",
                     "decisions/0008-versioning-and-release-rules.md"):
            self.assertIn(home, body)
        self.assertIn("VS Code tasks", body)

    # One key term per rule, so that a rule cannot disappear unnoticed; the wording around it may change.
    def test_section_5_keeps_limits_at_their_point_of_use(self):
        body = section(self.GUIDE, "### Limits stay where the reader uses them")
        for needle in ("point of use", "one short sentence", "provenance", "fixes the page"):
            self.assertIn(needle, body)

    def test_section_7_sets_the_operating_system_and_platform_wording(self):
        body = section(self.GUIDE, "## 7. Operating systems, Zephyr and other platforms")
        for needle in ("any operating system", "\"Linux\"", "prerequisite", "previous platform"):
            self.assertIn(needle, body)

    def test_section_3_keeps_the_cited_targets(self):
        body = section(self.GUIDE, "### Paths and anchors that other files cite")
        self.assertIn("tests/docs/test_stable_anchors.py", body)
        self.assertIn("old place", body)


TEMPLATE_README = "templates/product/README.md"
STARTING_POINT = "## Choose a starting point"
STARTING_POINT_ANCHOR = "templates/product/README.md#choose-a-starting-point"


class StartingPointAndReadinessSummary(unittest.TestCase):
    """One comparison of the two starting points, in one home, and a summary over the readiness table."""

    def test_the_template_readme_compares_the_two_starting_points_in_one_table(self):
        body = section(TEMPLATE_README, STARTING_POINT)
        self.assertIn("| | Application template | Core product sample |", body)
        for row in ("Application example", "Own repository layout", "West manifest and pin",
                    "Steps to create the product repository", "Board support"):
            with self.subTest(row=row):
                self.assertIn(f"| {row} |", body)

    def test_the_comparison_has_one_home_that_the_map_and_the_sample_link(self):
        self.assertIn(f"(../{STARTING_POINT_ANCHOR})", flat("docs/README.md"))
        self.assertIn("(../../templates/product/README.md#choose-a-starting-point)",
                      flat("samples/core_product/README.md"))
        for page in ("docs/README.md", "samples/core_product/README.md", "docs/product-composition.md"):
            with self.subTest(page=page):
                self.assertNotIn("| Board support |", read(page))

    def test_component_readiness_opens_with_a_summary_table_before_the_readiness_table(self):
        text = read("docs/component-readiness.md")
        summary = text.index(SUMMARY_HEADER)
        self.assertLess(summary, text.index("\n## Definitions\n"))
        self.assertLess(summary, text.index("| Component or item | Portable core status |"))

    def test_each_summary_cell_quotes_the_readiness_row_of_its_component(self):
        # A summary cell is one or more fragments separated by "; ". Each fragment appears word for word
        # in the same component's readiness cell: tier in "Provisional tier", evidence in "Strongest
        # evidence recorded", limit in "Known blockers or gaps". Only the first letter's case may differ.
        summary, readiness = readiness_tables(read("docs/component-readiness.md"))
        names = [row[0] for row in summary]
        self.assertEqual(summarised_components(readiness), set(names))
        self.assertEqual(len(names), len(set(names)), "a component has more than one summary row")
        for name, tier, evidence, limit in summary:
            matches = [row for row in readiness if row[0] == name or row[0].startswith(name + " (")]
            with self.subTest(component=name):
                self.assertEqual(1, len(matches), name)
                row = matches[0]
                for cell, source in ((tier, row[6]), (evidence, row[4]), (limit, row[5])):
                    for fragment in cell.split("; "):
                        self.assertTrue(quoted(fragment, source), f"{fragment!r} not in {source!r}")

    def test_each_summary_row_keeps_the_leading_tier_and_strongest_evidence_level_of_its_readiness_row(self):
        # Quoting alone lets a summary reorder tier parts or drop to a lower level that the readiness
        # cell also mentions. The first tier word and the highest evidence level must stay the same.
        summary, readiness = readiness_tables(read("docs/component-readiness.md"))
        for name, tier, evidence, _limit in summary:
            row = next(row for row in readiness if row[0] == name or row[0].startswith(name + " ("))
            with self.subTest(component=name):
                self.assertEqual(leading_tier(row[6]), leading_tier(tier))
                self.assertEqual(strongest_level(row[4]), strongest_level(evidence))


SUMMARY_HEADER = "| Component | Provisional tier | Evidence level | Main limit |"


def plain_cell(cell):
    """A table cell without links, bold markup or repeated spaces."""
    cell = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", cell).replace("**", "")
    return " ".join(cell.split())


def table_rows(text, header):
    """The body rows of the Markdown table under a header line, as lists of plain cells."""
    lines = text[text.index(header):].splitlines()[2:]
    rows = []
    for line in lines:
        if not line.startswith("|"):
            break
        rows.append([plain_cell(c) for c in line.strip().strip("|").split(" | ")])
    return rows


def readiness_tables(text):
    summary = table_rows(text, SUMMARY_HEADER)
    readiness = table_rows(text, "| Component or item | Portable core status |")
    return summary, readiness


def summarised_components(readiness):
    """The names the summary must list: the readiness rows above "File variants and compositions", then the
    Framework row without its parenthesis."""
    names = [row[0] for row in readiness]
    components = names[:names.index("File variants and compositions")]
    framework = next(name for name in names if name.startswith("Framework "))
    return set(components) | {framework.split(" (", 1)[0]}


def quoted(fragment, source):
    return fragment in source or (fragment[:1].swapcase() + fragment[1:]) in source


def leading_tier(cell):
    """The first word of a tier cell, such as "Experimental"."""
    return re.match(r"[A-Za-z]+", cell).group(0)


def strongest_level(cell):
    """The highest evidence level E1 to E4 that a cell records, or None. "No E3 or E4 recorded" does not count."""
    cell = re.sub(r"\bNo E[1-4](?: or E[1-4])*", "", cell)
    levels = re.findall(r"\bE[1-4]\b", cell)
    return max(levels) if levels else None


MAP = "docs/README.md"
ROLES = ("Application developer", "Platform contributor", "Product repository and family repository")
RECORDS_HEADING = "## Studies and records: skip unless"
MONTHS = "January|February|March|April|May|June|July|August|September|October|November|December"
DATE = re.compile(rf"20\d\d-\d\d-\d\d|\d{{1,2}} (?:{MONTHS}) 20\d\d")
# Folders and pages whose content is dated (docs/documentation-guidelines.md, section 2).
DATED_PREFIXES = ("docs/research/", "docs/plans/", "docs/history/", "docs/evidence/", "docs/baseline.md",
                  "docs/implementation-status.md")


def page_types():
    import json
    return json.loads(read("tests/build/fixtures/docs_page_types.json"))["types"]


def top_level_records():
    return sorted(p for p, kind in page_types().items() if kind == "record" and p.count("/") == 1)


def map_links(text):
    """Repository paths that a part of the map links, without anchors."""
    found = set()
    for target in RELATIVE_LINK.findall(text):
        if re.match(r"[a-z]+:", target):
            continue
        found.add(os.path.relpath(REPO / "docs" / target, REPO).replace(os.sep, "/"))
    return found


def doc_path(target):
    """The repository path of a link target written in docs/README.md."""
    return os.path.relpath(REPO / "docs" / target, REPO).replace(os.sep, "/")


def section_of(text, heading):
    """The text under a "##" heading, up to the next "##" heading."""
    start = text.index(f"\n## {heading}\n")
    end = text.find("\n## ", start + 1)
    return text[start:end if end != -1 else len(text)]


def role_list(text, role, name):
    """One "###" list of a role section of the map."""
    part = section_of(text, role)
    start = part.index(f"\n### {name}\n")
    end = part.find("\n### ", start + 1)
    return part[start:end if end != -1 else len(part)]


def framework_list_links():
    """Repository paths that docs/framework/README.md links."""
    found = set()
    for target in RELATIVE_LINK.findall(read("docs/framework/README.md")):
        if not re.match(r"[a-z]+:", target):
            found.add(os.path.relpath(REPO / "docs/framework" / target, REPO).replace(os.sep, "/"))
    return found


# Framework detail that left the map for its home pages (owner decision of 2026-12-05): headings it had on this branch.
FRAMEWORK_DETAIL = ("What the framework provides", "Framework quick start", "Status and limits of the framework",
                    "Boards of the framework", "Start a product on the framework", "Change the framework",
                    "Where the framework's decisions are recorded", "Framework pages")


def split_map():
    text = read(MAP)
    start = text.index(f"\n{RECORDS_HEADING}\n")
    end = text.find("\n## ", start + 1)
    records = text[start:end if end != -1 else len(text)]
    return text[:start] + (text[end:] if end != -1 else ""), records


class OneEntryPoint(unittest.TestCase):
    """docs/README.md is the one map: three lists per role, and records only in their own section (docs plan PR2)."""

    def test_each_role_has_read_first_read_when_and_skip_unless_lists(self):
        text = read(MAP)
        for role in ROLES:
            with self.subTest(role=role):
                start = text.index(f"\n## {role}\n")
                end = text.index("\n## ", start + 1)
                part = text[start:end]
                found = re.findall(r"(?m)^### (.+)$", part)
                self.assertEqual(["Read first", "Read when", "Skip unless"], found)

    def test_no_list_outside_the_records_section_links_a_record(self):
        current, _ = split_map()
        records = set(top_level_records())
        offenders = sorted(p for p in map_links(current) if p in records or p.startswith(DATED_PREFIXES))
        self.assertEqual([], offenders)

    def test_the_records_section_lists_every_top_level_record(self):
        _, records = split_map()
        missing = [p for p in top_level_records() if p not in map_links(records)]
        self.assertEqual([], missing)

    def test_the_rt1060_pages_are_linked(self):
        linked = map_links(read(MAP))
        pages = sorted(p.relative_to(REPO).as_posix() for p in (REPO / "docs").glob("rt1060-*.md"))
        self.assertTrue(pages)
        self.assertEqual([], [p for p in pages if p not in linked])

    def test_every_top_level_record_opens_with_a_dated_status_line(self):
        undated = []
        for path in top_level_records():
            if path.startswith(FROZEN):
                continue
            opening = [line for line in read(path).splitlines() if line.strip() and not line.startswith("#")][:3]
            head = "\n".join(opening)
            if not (re.search(r"(?i)status", head) and DATE.search(head)):
                undated.append(path)
        self.assertEqual([], undated)

    # Owner decision of 2026-12-05 ("slim the map now"): the map is navigation only. The framework pages are listed
    # on docs/framework/README.md, which the map links and which sends the reader back to the map.
    def test_every_framework_page_is_listed_on_the_framework_page_list_and_the_map_links_it(self):
        listed = framework_list_links()
        pages = sorted(p.relative_to(REPO).as_posix() for p in (REPO / "docs/framework").rglob("*.md")
                       if p.name != "README.md")
        self.assertEqual([], [p for p in pages if p not in listed])
        self.assertIn("docs/framework/README.md", map_links(read(MAP)))

    def test_the_framework_pages_are_reachable_from_the_map_and_point_back_to_it(self):
        linked = map_links(section_of(read(MAP), "Framework"))
        for page in ("docs/framework/README.md", "docs/framework/repository-readme.md"):
            self.assertIn(page, linked)
        opening = read("docs/framework/README.md").split("\n## ", 1)[0]
        self.assertIn("](../README.md)", opening)

    def test_the_map_holds_none_of_the_moved_framework_sections(self):
        names = headings(MAP)
        for moved in FRAMEWORK_DETAIL:
            self.assertNotIn(moved, names)
        # The Framework section is a few links, with no subsections of its own.
        self.assertNotIn("\n### ", section_of(read(MAP), "Framework"))

    def test_the_application_developer_reads_three_pages_first(self):
        part = role_list(read(MAP), "Application developer", "Read first")
        items = re.findall(r"(?m)^\d+\. (.*)$", part)
        first = [doc_path(RELATIVE_LINK.findall(item)[0]) for item in items]
        self.assertEqual(["docs/getting-started.md", "docs/tutorial.md", "docs/choosing-an-api.md"], first)

    def test_the_application_developer_reads_the_overview_pages_when_a_task_needs_them(self):
        linked = map_links(role_list(read(MAP), "Application developer", "Read when"))
        for page in ("docs/architecture.md", "docs/component-readiness.md", "docs/framework/native-sim-interactive.md"):
            self.assertIn(page, linked)
        # The first Hello Crux success leads on to operating the base image by hand. The map offers it once,
        # under "Read when", with its development-only limit and its linked prerequisites.
        item = next(line for line in role_list(read(MAP), "Application developer", "Read when").splitlines()
                    if "(framework/native-sim-interactive.md)" in line)
        for words in ("Hello Crux", "development only",
                      "(framework/tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest)"):
            self.assertIn(words, item)
        first = role_list(read(MAP), "Application developer", "Read first")
        self.assertNotIn("docs/framework/native-sim-interactive.md", map_links(first))

    def test_every_page_the_map_links_exists(self):
        missing = sorted(p for p in map_links(read(MAP)) if not (REPO / p).exists())
        self.assertEqual([], missing)


if __name__ == "__main__":
    unittest.main()
