# SPDX-License-Identifier: Apache-2.0
"""Checks of the navigation pages and of the terminology that the documents share.

The index must list every document of docs/framework/, the links of the new pages must
resolve, the glossary must define the words that the pages use, and the headings of the step recipe must
follow one numbering scheme."""

import pathlib
import re
import subprocess
import sys
import unittest

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
DOCS = ROOT / "docs" / "framework"
NEW_PAGES = ("docs/framework/README.md", "docs/framework/first-change.md", "docs/framework/reviewing.md")
# Documents whose wording this change owns. Findings are kept as recorded and are not listed.
OWNED = (
    "docs/framework/repository-readme.md", "docs/framework/README.md", "docs/framework/first-change.md", "docs/framework/reviewing.md",
    "docs/framework/adding-a-capability.md", "docs/glossary.md", "docs/framework/architecture.md", "docs/framework/composition-zone.md",
)
# Pages that another change writes. A link to one of them is checked as soon as the page, or the
# heading for an anchor, exists, and is skipped while it is missing. Remove an entry from this set
# when the page has been merged, so that the link is checked without an exception.
PLANNED_PAGES = {"docs/framework/troubleshooting.md"}
PLANNED_ANCHORS = set()
# The board records of the framework, moved unchanged from the removed findings folder. Only the folder README is
# written for the new place; the records keep their text, so their relative links name the old folder.
BOARD_RECORDS = "docs/evidence/framework/README.md"
# The design documents dropped this file-name prefix. The board record index is accepted evidence and keeps
# its links to the old names, so such a link is checked against the document's current name.
RETIRED_DESIGN_PREFIX = "docs/framework/design/" + "controller-"
FIVE = ("docs/framework/repository-readme.md", "docs/framework/roadmap.md", "docs/framework/architecture.md", "docs/framework/getting-started.md",
        "docs/framework/contributing.md")


def read(name):
    return (ROOT / name).read_text()


def flat(name):
    return " ".join(read(name).split())


def without_code(body):
    return re.sub(r"```.*?```", "", body, flags=re.S)


def slug(heading):
    heading = heading.strip().lower().replace("`", "")
    heading = re.sub(r"[^\w\- ]", "", heading)
    return heading.replace(" ", "-")


def anchors(name):
    found, seen = set(), {}
    for line in without_code(read(name)).splitlines():
        match = re.match(r"#{1,6}\s+(.*)$", line)
        if match:
            base = slug(match.group(1))
            count = seen.get(base, 0)
            seen[base] = count + 1
            found.add(base if count == 0 else f"{base}-{count}")
    return found


def links(name):
    """Relative link targets of a document, as (path from the repository root, anchor)."""
    out = []
    base = (ROOT / name).parent
    for target in re.findall(r"\[[^\]]*\]\(([^)\s]+)\)", without_code(read(name))):
        if re.match(r"[a-z]+:", target):
            continue
        path, _, anchor = target.partition("#")
        resolved = (base / path).resolve() if path else (ROOT / name).resolve()
        out.append((str(resolved.relative_to(ROOT)), anchor, target))
    return out


def documents():
    names = sorted(p.relative_to(DOCS) for p in DOCS.glob("*.md"))
    return [n for n in names if str(n) != "README.md"]


def sentences(text):
    text = re.sub(r"`[^`]*`", "X", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    # A list item is a sentence of its own, with or without a final full stop.
    text = re.sub(r"\s*\n\s*(?:[-*]|\d+\.) ", ". ", text)
    return [s for s in re.split(r"(?<=[.!?])\s+", " ".join(text.split())) if s]


def section(name, heading):
    body = read(name)
    start = body.index(f"## {heading}")
    end = body.find("\n## ", start + 3)
    return body[start:end if end != -1 else len(body)]


class Index(unittest.TestCase):
    def test_the_index_exists(self):
        self.assertTrue((DOCS / "README.md").is_file())

    def test_the_index_lists_every_document_of_docs(self):
        targets = {path for path, _, _ in links("docs/framework/README.md")}
        missing = [f"docs/framework/{n}" for n in documents() if f"docs/framework/{n}" not in targets]
        self.assertEqual([], missing, "docs/framework/README.md does not link these documents")

    def test_the_index_has_a_role_path_for_each_task(self):
        body = read("docs/framework/README.md")
        for heading in ("I want to run it", "I want to change code", "I want to add a capability",
                        "I want to review", "I want to know why"):
            self.assertRegex(body, rf"(?m)^#{{2,3}} {heading}\b", heading)

    def test_the_index_says_where_decisions_are_recorded(self):
        body = read("docs/framework/README.md")
        self.assertRegex(body, r"(?m)^## Where decisions are recorded$")
        part = section("docs/framework/README.md", "Where decisions are recorded")
        for needle in ("docs/decisions/", "roadmap.md", "CONTRIBUTING.md"):
            self.assertIn(needle, part, needle)

    def test_every_listed_page_has_a_type_and_no_reading_time(self):
        rows = [line for line in read("docs/framework/README.md").splitlines()
                if line.startswith("|") and "](" in line]
        self.assertGreaterEqual(len(rows), len(documents()))
        # The type names are the ones the documentation guidelines define in "One purpose per page".
        types = set(re.findall(r"(?m)^\| \*\*([A-Z][A-Za-z -]+?)\*\*",
                               section("docs/documentation-guidelines.md", "2. One purpose per page")))
        self.assertEqual({"Entry", "Tutorial", "How-to guide", "Reference", "Explanation", "Dated", "Template"}, types)
        for row in rows:
            cells = [c.strip() for c in row.strip().strip("|").split("|")]
            self.assertEqual(3, len(cells), row)
            self.assertIn(cells[1], types, row)
        self.assertNotIn("Reading time", read("docs/framework/README.md"))
        self.assertNotIn("Reading time", read("docs/README.md"))


class Links(unittest.TestCase):
    def test_every_link_of_the_new_pages_resolves(self):
        for name in NEW_PAGES:
            for path, anchor, target in links(name):
                if path in PLANNED_PAGES and not (ROOT / path).exists():
                    continue
                self.assertTrue((ROOT / path).exists(), f"{name}: {target}")
                if anchor and (ROOT / path).suffix == ".md":
                    if (path, anchor) in PLANNED_ANCHORS and anchor not in anchors(path):
                        continue
                    self.assertIn(anchor, anchors(path), f"{name}: {target}")

    def test_every_link_of_the_edited_pages_resolves(self):
        for name in OWNED:
            for path, anchor, target in links(name):
                if path in PLANNED_PAGES and not (ROOT / path).exists():
                    continue
                self.assertTrue((ROOT / path).exists(), f"{name}: {target}")
                if anchor and (ROOT / path).suffix == ".md":
                    if (path, anchor) in PLANNED_ANCHORS and anchor not in anchors(path):
                        continue
                    self.assertIn(anchor, anchors(path), f"{name}: {target}")

    def test_every_link_of_the_board_record_index_resolves(self):
        name = BOARD_RECORDS
        for path, anchor, target in links(name):
            if path.startswith(RETIRED_DESIGN_PREFIX):
                self.assertFalse((ROOT / path).exists(), f"{name}: {target}")
                path = "docs/framework/design/" + path[len(RETIRED_DESIGN_PREFIX):]
            self.assertTrue((ROOT / path).exists(), f"{name}: {target}")
            if anchor and (ROOT / path).suffix == ".md":
                self.assertIn(anchor, anchors(path), f"{name}: {target}")

    def test_the_new_pages_are_linked_from_the_readme(self):
        targets = {path for path, _, _ in links("docs/framework/repository-readme.md")}
        for name in NEW_PAGES:
            self.assertIn(name, targets, name)


class IndexCoverage(unittest.TestCase):
    def index_pages(self):
        return {path for path, _, _ in links("docs/framework/README.md")}

    def test_the_five_documents_of_the_reading_path_are_in_the_index(self):
        pages = self.index_pages()
        for name in FIVE:
            self.assertIn(name, pages, name)

    def test_the_readme_points_at_the_main_pages_for_the_next_read(self):
        # The README task table links the main pages, and the index lists every page.
        targets = {path for path, _, _ in links("docs/framework/repository-readme.md")}
        for name in FIVE[1:]:
            self.assertIn(name, targets, name)
        self.assertIn("docs/framework/tutorial.md", targets)

    def test_the_board_record_index_is_in_the_index(self):
        self.assertIn(BOARD_RECORDS, self.index_pages())

    def test_the_readme_reading_path_points_at_the_index(self):
        self.assertIn("docs/framework/README.md", {p for p, _, _ in links("docs/framework/repository-readme.md")})


class Glossary(unittest.TestCase):
    ENTRIES = (
        "Product", "PASS, REVISE and ESCALATE", "Files that need a reviewed change", "Reviewer",
        "Owner", "Operator", "Composition", "Product include check", "Platform",
        "Hashes and numbers", "Maintainer",
    )

    def test_the_glossary_defines_the_new_entries(self):
        body = read("docs/glossary.md")
        for entry in self.ENTRIES:
            self.assertRegex(body, rf"(?m)^\*\*{re.escape(entry)}\.\*\*", entry)

    def test_the_glossary_says_what_product_means_and_does_not_mean(self):
        body = flat("docs/glossary.md")
        # Approved behaviour change: the entry takes Crux's sense of the word.
        self.assertIn("a firmware repository outside this repository that is built on Crux", body)
        self.assertIn("This repository is not a product.", body)

    def test_the_composition_entry_lists_four_meanings(self):
        part = re.search(r"\*\*Composition\.\*\*(.*?)\n\n\*\*", read("docs/glossary.md"), re.S)
        self.assertIsNotNone(part)
        self.assertGreaterEqual(len(re.findall(r"(?m)^\d\. ", part.group(1))), 4)

    def test_the_owner_entries_agree_with_the_readme_and_security(self):
        glossary = flat("docs/glossary.md")
        self.assertIn("the repository owner", flat("docs/framework/security.md"))
        self.assertIn("\"the repository owner\"", glossary)
        self.assertIn("the repository owner", flat("docs/framework/repository-readme.md"))

    def test_the_verdict_entry_matches_contributing(self):
        glossary = flat("docs/glossary.md")
        contributing = flat("docs/framework/contributing.md")
        self.assertIn("`PASS`, `REVISE` or `ESCALATE`", contributing)
        for needle in ("`PASS`", "`REVISE`", "`ESCALATE`", "one re-check",
                       "unmet acceptance criterion", "factual error"):
            self.assertIn(needle, glossary, needle)

    def test_the_reviewed_files_entry_points_at_the_list(self):
        self.assertIn("adding-a-capability.md#files-that-need-a-reviewed-change",
                      read("docs/glossary.md"))
        self.assertIn("files-that-need-a-reviewed-change", anchors("docs/framework/adding-a-capability.md"))


class Terminology(unittest.TestCase):
    OLD_NAMES = ("include check script of the Crux style kit", "Crux product include check",
                 "crux-pilot style kit", "style kit include check", "Crux style kit")

    def test_the_include_check_has_one_name_in_the_documents_that_this_change_owns(self):
        for name in OWNED:
            body = flat(name)
            for old in self.OLD_NAMES:
                self.assertNotIn(old, body, f"{name}: {old}")
        self.assertIn("the product include check", flat("docs/framework/composition-zone.md"))
        self.assertIn("the product include check", flat("docs/glossary.md"))

    def test_the_new_pages_use_no_process_wording(self):
        for name in NEW_PAGES:
            self.assertNotRegex(read(name), r"(?i)\b(claude|assistant|chatgpt|llm|agent)\b", name)
            self.assertNotRegex(read(name), r"/Users/|/home/|/private/|[A-Z]:\\", name)

    def test_no_owned_document_keeps_a_dated_or_historical_phrase(self):
        for name in OWNED:
            body = flat(name)
            for phrase in ("Measured on `main` at merge", "in a later commit", "because it was missed",
                           "arrived with"):
                self.assertNotIn(phrase, body, f"{name}: {phrase}")

    def test_the_readme_defines_its_acronyms_where_it_first_uses_them(self):
        # A term that the README does not use needs no definition there; the glossary has them all.
        body = flat("docs/framework/repository-readme.md")
        rules = {
            "EVKB": r"(evaluation board[^.]{0,40}EVKB|EVKB[^.]{0,60}evaluation board)",
            "SNTP": r"SNTP[^.]{0,5}\(?[^.]{0,20}(network time|Simple Network Time Protocol)",
            "Twister": r"Twister[^.]{0,5}\(?[^.]{0,20}test runner",
            "ztest": r"ztest[^.]{0,5}\(?[^.]{0,20}test framework",
            "MDIO": r"MDIO[^.]{0,5}\(?[^.]{0,30}(management|Ethernet)",
            "SBOM": r"SBOM[^.]{0,5}\(?[^.]{0,30}(bill of materials|list of)",
            "PASS": r"`PASS`[^.]{0,5}\(?[^.]{0,60}(no blocking|reviewer)",
        }
        for term in ("EVKB", "SNTP", "Twister"):
            self.assertIn(term, body, term)
        glossary = flat("docs/glossary.md")
        for term in rules:
            self.assertIn(term, glossary, term)
        for term, pattern in rules.items():
            first = re.search(rf"(?<![\w-]){re.escape(term)}(?![\w])" if term != "PASS" else r"`PASS`", body)
            if first is None:
                continue
            definition = re.search(pattern, body)
            self.assertIsNotNone(definition, f"{term} is not defined")
            self.assertLessEqual(definition.start(), first.start() + 140, f"{term} is defined late")

    def test_the_long_readme_passages_are_short_sentences(self):
        body = read("docs/framework/repository-readme.md")
        passages = {
            "first paragraphs": " ".join(body.split("\n\n")[1:4]),
            "status": section("docs/framework/repository-readme.md", "Status"),
            "quick start": section("docs/framework/repository-readme.md", "Quick start"),
        }
        for label, text in passages.items():
            for sentence in sentences(text):
                self.assertLessEqual(len(sentence.split()), 40, f"{label}: {sentence}")

    # Approved behaviour change: the README is an entry page. The role sentence lives in CONTRIBUTING.md,
    # the README keeps "no release" in its introduction, and the board record is on the roadmap.
    def test_the_role_sentence_and_the_pinned_readme_facts_stay(self):
        # Approved behaviour change: "the framework", not the former name.
        self.assertIn("The framework is the optional layer of Crux for building products", flat("docs/framework/contributing.md"))
        text = flat("docs/framework/repository-readme.md")
        self.assertIn("There is no release.", text)
        self.assertIn("](roadmap.md)", text)
        # Behaviour change (issue 138): `base` has a narrow board record, `minimal` has none.
        self.assertIn("No `minimal` image has run on a board.", flat("docs/framework/roadmap.md"))
        self.assertIn("one of boot log lines of the `base` image across resets", flat("docs/framework/roadmap.md"))


class EntryPageHomes(unittest.TestCase):
    """The README says what the repository is; the details and the contributor rules have their own homes."""

    # Approved behaviour change: the opening says what the framework is of, not the former name.
    OPENING = ("The framework is the optional layer of [Crux](https://github.com/wonny-labs/crux), "
               "a reusable embedded software platform, for building devices.")

    def test_the_readme_opens_with_what_it_is_its_two_parts_and_its_state(self):
        intro = " ".join(read("docs/framework/repository-readme.md").split("\n## ")[0].split())
        for needle in (self.OPENING, "- **Framework:**", "- **Starter template:**", "(../../templates/product/README.md)",
                       "It is part of the Zephyr module `crux`.", "developers of device products",
                       "not a finished product", "There is no release.",
                       "On a board, only boot log lines of the `base` image across resets are recorded",
                       "(#status-and-limits)"):
            self.assertIn(needle, intro, needle)
        self.assertNotRegex(intro, r"(?i)linux")

    def test_the_readme_summarises_what_it_provides_and_links_the_reference(self):
        part = section("docs/framework/repository-readme.md", "What it provides")
        self.assertIn(len(re.findall(r"(?m)^- ", part)), (4, 5))
        self.assertIn("(capabilities.md)", part)
        self.assertNotIn("|", part)

    def test_the_readme_status_is_short_and_links_the_roadmap(self):
        part = section("docs/framework/repository-readme.md", "Status and limits")
        self.assertLessEqual(len([line for line in part.splitlines()[1:] if line.strip()]), 5)
        self.assertIn("(roadmap.md)", part)

    def test_the_build_configuration_table_is_in_the_capabilities_reference_only(self):
        reference = section("docs/framework/capabilities.md", "Build configurations")
        self.assertIn("| Capability | Build configuration | Code to read |", reference)
        for needle in ("`base`", "`minimal`", "`framework/src/framework.c`", "`tests/framework/fixture/image/src/composition.c`",
                       "(architecture.md#how-crux-is-consumed)", "(adding-a-capability.md)"):
            self.assertIn(needle, reference, needle)
        self.assertNotIn("Code to read |", read("docs/framework/repository-readme.md"))
        self.assertNotIn("Code to read |", read("docs/README.md"))
        for path in re.findall(r"`([\w./]+/[\w./]*)`", reference):
            self.assertTrue((ROOT / path).exists(), path)

    def test_the_contributor_rules_and_the_downstream_check_left_the_readme(self):
        contributing, architecture = flat("docs/framework/contributing.md"), flat("docs/framework/architecture.md")
        self.assertIn("downstream integration project", contributing)
        self.assertIn("CI builds it against the Crux components of the same clone", contributing)
        self.assertIn("through public headers, public targets and approved composition interfaces only", architecture)
        self.assertIn("an optional layer of the repository", architecture)
        for moved in ("downstream integration project", "composition interfaces only", "adds no public interface"):
            self.assertNotIn(moved, flat("docs/framework/repository-readme.md"), moved)

    def test_the_glossary_platform_entry_is_one_line_with_a_link(self):
        entry = re.search(r"(?ms)^\*\*Platform\.\*\*.*?(?=\n\n)", read("docs/glossary.md")).group(0)
        self.assertEqual(1, len(entry.splitlines()))
        # Approved change (one glossary for all of Crux): "this firmware" of the framework's own glossary is a product's firmware.
        for needle in ("(https://github.com/wonny-labs/crux)", "Zephyr", "a product's firmware"):
            self.assertIn(needle, entry, needle)


class AddingACapability(unittest.TestCase):
    PAGE = "docs/framework/adding-a-capability.md"

    def headings(self):
        return [m.groups() for m in re.finditer(r"(?m)^(#{2,3}) (.*)$", without_code(read(self.PAGE)))]

    def test_numbered_sections_use_one_scheme(self):
        top = [t for level, t in self.headings() if level == "##"]
        numbered = [int(m.group(1)) for t in top if (m := re.match(r"(\d+)\. ", t))]
        self.assertEqual(list(range(1, len(numbered) + 1)), numbered)
        self.assertGreaterEqual(len(numbered), 5)
        # Unnumbered sections come after the numbered ones, never between them.
        flags = [bool(re.match(r"\d+\. ", t)) for t in top]
        self.assertEqual(sorted(flags, reverse=True), flags)

    def test_subsections_carry_the_number_of_their_section(self):
        current, expected = None, 0
        for level, title in self.headings():
            if level == "##":
                match = re.match(r"(\d+)\. ", title)
                current, expected = (int(match.group(1)) if match else None), 0
            elif current is not None:
                expected += 1
                self.assertTrue(title.startswith(f"{current}.{expected} "), title)
            else:
                self.fail(f"a subsection outside a numbered section: {title}")

    def test_the_checklist_covers_spdx_format_tidy_and_patch_style(self):
        part = section(self.PAGE, [t for l, t in self.headings() if l == "##" and "heck list" in t][0])
        for needle in ("SPDX-License-Identifier: Apache-2.0", "scripts/framework/check_spdx.py",
                       "scripts/check-format.sh", "scripts/framework/analyze_host.py", "scripts/check-patch.sh"):
            self.assertIn(needle, part, needle)

    def test_the_spdx_rule_matches_what_the_script_covers(self):
        script = read("scripts/framework/check_spdx.py")
        for needle in ("CMakeLists.txt", "Kconfig", ".py", ".sh", ".cmake", ".c", ".h"):
            self.assertIn(needle, script)
        body = flat(self.PAGE)
        self.assertIn("first line", body)
        self.assertIn("the second line when the first is a shebang", body)
        self.assertIn("`.conf` files, devicetree overlays, documents", body)

    def test_the_drivers_and_hal_section_states_the_rule_and_where_the_reasoning_lives(self):
        titles = [t for level, t in self.headings() if level == "##"]
        title = "Drivers and HAL: what the rule is and where the reasoning lives"
        found = [t for t in titles if t.endswith(title)]
        self.assertEqual(1, len(found), titles)
        self.assertRegex(found[0], r"^\d+\. ")
        part = " ".join(section(self.PAGE, found[0]).split())
        for needle in ("GPIO, I2C and SPI", "../composition-interfaces.md", "roadmap.md",
                       "composition-zone.md", "architecture.md", "docs/choosing-an-api.md"):
            self.assertIn(needle, part, needle)

    def test_the_list_of_files_that_need_a_reviewed_change_is_still_there(self):
        self.assertIn("files-that-need-a-reviewed-change", anchors(self.PAGE))


class Changelog(unittest.TestCase):
    def test_the_unreleased_section_records_the_new_pages(self):
        # Approved change (one documentation set): the framework change log is deleted (ADR-0008 O8);
        # the index, not a change log, records the new pages.
        self.assertFalse((ROOT / "docs/framework/changelog.md").exists())
        index = read("docs/framework/README.md")
        for name in ("(first-change.md)", "(reviewing.md)"):
            self.assertIn(name, index, name)


class ReviewingProvenance(unittest.TestCase):
    """Every checklist item of the reviewer page names a CONTRIBUTING.md section or says Practice."""

    def test_each_item_cites_contributing_or_is_marked_practice(self):
        items = re.findall(r"(?ms)^- \[ \] (.*?)(?=^- \[ \]|^## |\Z)", read("docs/framework/reviewing.md"))
        self.assertGreaterEqual(len(items), 30)
        # Items of sections 4 (documents) are marked practice as a group by the section introduction.
        in_docs = set()
        body = read("docs/framework/reviewing.md")
        start = body.index("## 4. Documentation changes")
        end = body.index("## 5.")
        for item in re.findall(r"(?ms)^- \[ \] (.*?)(?=^- \[ \]|^## |\Z)", body[start:end]):
            in_docs.add(item)
        for item in items:
            flat_item = " ".join(item.split())
            if item in in_docs:
                continue
            self.assertTrue("Practice" in flat_item or "CONTRIBUTING.md" in flat_item,
                            flat_item[:80])

    def test_the_items_that_the_review_found_uncited_are_now_marked(self):
        body = " ".join(read("docs/framework/reviewing.md").split())
        for needle in ("CI results were read for the head commit.** Practice.",
                       "Practice, from decision D8 of the specification",
                       "each extended for the new service. Practice.",
                       "\"Extend a check rather than loosen it.\"",
                       "Practice: it also gives the command or configuration",
                       "Practice: the kinds of result are kept apart",
                       "Practice: failures and skipped checks are listed too"):
            self.assertIn(needle, body, needle)
        # Approved change (one documentation set): the rule lives in the one rulebook.
        self.assertIn("Extend a check rather than loosen it.", read("CONTRIBUTING.md"))


class NewPages(unittest.TestCase):
    def test_the_first_change_tutorial_names_the_steps_and_the_commands(self):
        body = read("docs/framework/first-change.md")
        for needle in ("git switch -c", "cmake -S tests/framework/host", "ctest --test-dir",
                       "python -m unittest discover -s tests/framework/tooling", "python scripts/framework/check_boundary.py",
                       "scripts/check-format.sh", "python scripts/framework/check_spdx.py", "<type>: <summary>",
                       "what was checked", "was not run", "tests/framework/host/test_time_sync_policy.c"):
            self.assertIn(needle, body, needle)
        self.assertIn("contributing.md#build-and-test", " ".join(body.split()))

    def test_the_first_change_example_message_follows_the_commit_rules(self):
        for subject in re.findall(r"(?m)^git commit -m \"([^\"]+)\"", read("docs/framework/first-change.md")):
            self.assertLess(len(subject), 72, subject)
            self.assertRegex(subject, r"^(feat|fix|docs|test|build|ci|refactor|chore): [a-z]", subject)
            self.assertFalse(subject.endswith("."), subject)

    def test_the_reviewing_checklist_cites_contributing_and_the_three_verdicts(self):
        body = flat("docs/framework/reviewing.md")
        for needle in ("`PASS`", "`REVISE`", "`ESCALATE`", "CONTRIBUTING.md", "one re-check",
                       "unmet acceptance criterion", "factual error", "Measured", "Inferred",
                       "Recorded", "Open", "files-that-need-a-reviewed-change",
                       "CONTRIBUTING.md does not say"):
            self.assertIn(needle, body, needle)


class StaticAnalysisLimits(unittest.TestCase):
    """CONTRIBUTING.md states what the analysis does not cover, and its statements agree with the files."""

    HEADING = "Static analysis and coding standard"

    def part(self):
        return " ".join(section("docs/framework/contributing.md", self.HEADING).split())

    @staticmethod
    def repository_files():
        """Tracked and untracked, not ignored, files. Without Git: the files outside dot and build folders."""
        try:
            out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-z", "--cached", "--others",
                                  "--exclude-standard"], check=True, capture_output=True).stdout
            return [n.decode() for n in out.split(b"\0") if n]
        except (OSError, subprocess.CalledProcessError):
            return [str(p.relative_to(ROOT)) for p in ROOT.rglob("*")
                    if p.is_file() and not any(part.startswith(".") or part == "build"
                                               for part in p.relative_to(ROOT).parts[:-1])]

    @staticmethod
    def host_built():
        sys.path.insert(0, str(ROOT / "tests" / "framework" / "tooling"))
        import test_contributing_standard as standard
        return sorted(standard.host_built_sources())

    def test_the_section_exists_and_the_map_keeps_no_copy_of_the_limits(self):
        self.assertRegex(read("docs/framework/contributing.md"), rf"(?m)^## {self.HEADING}$")
        self.assertNotIn("Known limits, not scheduled", read("docs/framework/README.md"))

    def test_the_number_of_analysed_sources_agrees_with_the_files(self):
        self.assertIn(f"{len(self.host_built())} sources that the host tests build", self.part())

    def test_the_analysis_statements_are_true(self):
        part = self.part()
        script = read("scripts/framework/analyze_host.py")
        self.assertIn("return 1 if status else 0", script)
        self.assertIn("It does so without failing", part)
        tidy = read(".clang-tidy")
        self.assertRegex(tidy, r"(?m)^\s*readability-identifier-naming\s*$")
        self.assertNotIn("CheckOptions", tidy)
        self.assertIn("`readability-identifier-naming` without options, so it checks no naming rule", part)
        names = " ".join(pathlib.PurePosixPath(n).name for n in self.repository_files())
        for config in (".yamllint", ".shellcheckrc", ".flake8", ".pylintrc", "ruff.toml", ".cmake-format"):
            self.assertNotIn(config, names)
        workflows = " ".join(p.read_text() for p in (ROOT / ".github" / "workflows").glob("*.yml"))
        # The checks of the workflows are in scripts/ci (the CI map file and its scripts).
        workflows += " ".join(p.read_text() for p in ci_map.ci_sources())
        for tool in ("shellcheck", "yamllint", "ruff", "flake8", "pylint", "cmake-lint"):
            self.assertNotIn(tool, workflows)
        self.assertIn("no linting of Python, shell, YAML and CMake", part)

    def test_the_untested_glue_statement_does_not_claim_all_glue(self):
        # The scenarios of tests/framework build the framework's glue, so only parts are untested.
        part = self.part()
        self.assertIn("Parts of the Zephyr-side glue are not run by any test", part)
        self.assertNotIn("**Zephyr-side glue is not run", read("docs/framework/contributing.md"))
        self.assertIn("crux_framework_start", read("tests/framework/base/src/test_base.c"))

    def test_the_untested_glue_statements_are_true(self):
        part = self.part()
        # The base image sits in the fixture folder; it is not a scenario.
        image = ROOT / "tests/framework/fixture/image"
        scenarios = " ".join(p.read_text() for p in ROOT.glob("tests/framework/**/CMakeLists.txt")
                             if not p.is_relative_to(image))
        self.assertNotIn("composition.c", scenarios)
        self.assertIn("composition.c", part)
        self.assertIn("script of the web management page", part)
        self.assertEqual([], [p for p in (ROOT / "tests" / "framework").rglob("*.js")])

    def test_the_board_status_has_one_home_the_roadmap(self):
        # Behaviour change (issue 138): two board records, each with its limit.
        self.assertIn("There are two board records: one of boot log lines of the `base` image across resets, "
                      "and one of the `net` image", flat("docs/framework/roadmap.md"))
        self.assertIn("it ran twice, on one RT1060-EVKB Rev B on one bench", flat("docs/framework/roadmap.md"))
        self.assertNotIn("ran twice", flat("docs/framework/repository-readme.md"))
        self.assertNotIn("ran twice", flat("docs/README.md"))


class BaseResetButtonRecord(unittest.TestCase):
    """The board record of the base image says what was seen and what was not (issue 138)."""

    NOTE = "docs/evidence/framework/base-reset-buttons.md"

    def test_the_note_names_its_revision_board_and_log_lines(self):
        text = flat(self.NOTE)
        for needle in ("23c682d3bb8d2b3147e58e69d3aad66bbc78505f",
                       "revision not confirmed", "issues/137", "`reset cause=0x002`", "`boot class=normal counter=0",
                       "`boot class=power counter=0", "`reset cause=0x024`"):
            self.assertIn(needle, text, needle)

    def test_the_note_claims_no_watchdog_or_software_reset_result(self):
        part = " ".join(section(self.NOTE, "Not shown").split())
        for needle in ("watchdog reset", "software reset", "removal of the supply", "non-zero boot counter",
                       "jumper J6", "network"):
            self.assertIn(needle, part, needle)

    def test_the_rule_pages_link_the_record(self):
        for page in ("docs/framework/board-bring-up.md", "docs/framework/design/framework-spec.md", "docs/framework/roadmap.md"):
            self.assertIn("evidence/framework/base-reset-buttons.md)", read(page), page)


class ShellExamples(unittest.TestCase):
    """A bash block must paste into a shell as written."""

    def test_no_double_quoted_commit_message_contains_a_backtick(self):
        # Backticks inside double quotes run a command in bash and zsh.
        pattern = re.compile(r"^git commit .*-m \"[^\"]*`", re.M)
        offenders = []
        files = ["docs/framework/repository-readme.md", "docs/framework/contributing.md", "docs/README.md"]
        files += [f"docs/framework/{name}" for name in documents()]
        for name in files:
            for block in re.findall(r"```bash\n(.*?)```", read(name), re.S):
                if pattern.search(block):
                    offenders.append(name)
        self.assertEqual([], sorted(set(offenders)))


if __name__ == "__main__":
    unittest.main()
