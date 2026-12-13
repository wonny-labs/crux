#!/usr/bin/env python3
"""Keep the repository README an entry point.

The README holds what a newcomer needs to decide and to start. Change history,
migration notes and per-component lifecycle belong on the pages that own them
(docs/README.md, "Keep the README an entry point"). This test looks only for
the usual markers of those topics, so it stays narrow and lexical.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
README = ROOT / "README.md"


LINK = re.compile(r"\]\(([^)\s]+)\)")


def links_of(text):
    """Relative Markdown link targets in the text."""
    return [t for t in LINK.findall(text) if not re.match(r"[a-z]+:", t)]


def slug(heading):
    """The anchor that GitHub gives a heading."""
    heading = heading.strip().lower().replace("`", "")
    heading = re.sub(r"[^\w\- ]", "", heading)
    return heading.replace(" ", "-")


def unresolved(base, target):
    """An empty string when the target file and its heading exist, otherwise the reason."""
    path, _, anchor = target.partition("#")
    file = (base / path).resolve()
    if not file.is_file():
        return f"{target}: no such file"
    if anchor and file.suffix == ".md":
        body = re.sub(r"(?ms)^```.*?^```", "", file.read_text(encoding="utf-8"))
        if anchor not in {slug(m) for m in re.findall(r"(?m)^#{1,6}\s+(.*)$", body)}:
            return f"{target}: no such heading"
    return ""

# Each marker names a topic that has its own home outside the README.
MARKERS = {
    r"\bwas removed\b|\bis removed\b": "change history: use the contract page",
    r"\bmigrat(e|ed|es|ing|ion)\b": "migration note: use the contract page",
    r"\bfrozen\b": "lifecycle: use docs/component-readiness.md",
    r"\bto be removed\b": "lifecycle: use docs/component-readiness.md",
    r"\bdeprecat(e|ed|es|ion)\b": "lifecycle: use docs/component-readiness.md",
    r"\bexperimental\b": "stability tier: use docs/component-readiness.md",
}


def findings(text):
    found = []
    for number, line in enumerate(text.splitlines(), start=1):
        for pattern, reason in MARKERS.items():
            match = re.search(pattern, line, re.IGNORECASE)
            if match:
                found.append(f"README.md:{number}: '{match.group(0)}' ({reason})")
    return found


class ReadmeScopeTest(unittest.TestCase):
    def test_the_readme_has_no_history_or_lifecycle_markers(self):
        self.assertEqual([], findings(README.read_text(encoding="utf-8")))

    def test_each_marker_is_found(self):
        samples = [
            "Crux Queue was removed; use Zephyr k_msgq",
            "see the migration note",
            "Execution (frozen for new product code)",
            "Device I/O (to be removed)",
            "The API is deprecated",
            "`image_state` (Experimental)",
        ]
        for sample in samples:
            with self.subTest(sample=sample):
                self.assertEqual(1, len(findings(sample)))

    # Approved behaviour change (owner decision of 2026-12-05, docs plan PR2): the intro describes Crux in
    # operating-system-neutral terms and names Zephyr and Linux as peers, instead of "It runs on Zephyr".
    def test_the_intro_is_operating_system_neutral_and_holds_no_forward_looking_intent(self):
        intro = README.read_text(encoding="utf-8").split("\n## ", 1)[0]
        self.assertNotIn("Zephyr firmware products", intro)
        self.assertNotIn("runs on Zephyr", intro)
        self.assertNotRegex(intro, r"(?i)zephyr[- ]based|zephyr module|zephyr add-on")
        self.assertIn("Zephyr", intro)
        self.assertIn("Linux", intro)
        self.assertNotRegex(intro, r"(?i)embedded linux")
        self.assertNotIn("docs/decisions/", intro)
        self.assertNotRegex(intro, r"(?i)supports? (embedded )?linux products")

    def test_the_readme_offers_a_zephyr_path_and_a_linux_path_side_by_side(self):
        text = README.read_text(encoding="utf-8")
        self.assertIn("\n## Choose a path\n", text)
        section = text.split("\n## Choose a path\n", 1)[1].split("\n## ", 1)[0]
        header = next(line for line in section.splitlines() if line.startswith("| "))
        self.assertIn("Zephyr path", header)
        self.assertIn("Linux path", header)
        # Today's Linux scope is stated where the Linux path starts, without dates or promised features.
        self.assertIn("development and tests", section)
        self.assertIn("not yet implemented", section)
        self.assertNotRegex(section, r"20\d\d")

    # Review of #704: each path links its own first success, and the test checks the destinations in the tree
    # it runs in (file and heading), not a count of links.
    def test_each_path_links_a_distinct_first_success_that_exists(self):
        text = README.read_text(encoding="utf-8")
        section = text.split("\n## Choose a path\n", 1)[1].split("\n## ", 1)[0]
        row = next(line for line in section.splitlines() if line.startswith("| First success"))
        cells = [c.strip() for c in row.strip().strip("|").split("|")]
        zephyr, linux = links_of(cells[1]), links_of(cells[2])
        self.assertEqual(1, len(zephyr), cells[1])
        self.assertEqual(1, len(linux), cells[2])
        self.assertNotEqual(zephyr[0], linux[0])
        self.assertIn("native_sim", cells[1])
        self.assertRegex(cells[1], r"(?i)no board|board is optional|without a board")
        for target in links_of(section):
            with self.subTest(target=target):
                self.assertEqual("", unresolved(ROOT, target))

    def test_the_map_links_the_same_entry_destinations_and_they_exist(self):
        docs = ROOT / "docs" / "README.md"
        text = docs.read_text(encoding="utf-8")
        # The map states today's Linux scope where it first names Linux for a product (review of #704).
        role = text.split("\n## Application developer\n", 1)[1].split("\n### ", 1)[0]
        self.assertIn("development and tests", role)
        self.assertIn("not yet implemented", role)
        targets = links_of(text)
        for wanted in ("tutorial.md#2-run-hello-crux-on-linux", "tutorial.md#7-run-hello-crux-on-native_sim",
                       "getting-started.md#the-normal-path"):
            with self.subTest(wanted=wanted):
                self.assertIn(wanted, targets)
                self.assertEqual("", unresolved(docs.parent, wanted))

    # First-success verification of #704 (F1): the README's set-up steps must not send a reader into the container
    # past the USB warning. The warning has one home, the normal path of getting-started.md, as the other
    # Reopen-in-Container steps link it (tests/build/test_docs_onboarding.py).
    def test_quick_start_sends_the_reader_to_the_normal_path_and_its_usb_warning(self):
        text = README.read_text(encoding="utf-8")
        quick = text.split("\n## Quick start\n", 1)[1].split("\n## ", 1)[0]
        warning = "(docs/getting-started.md#the-normal-path)"
        self.assertIn(warning, quick)
        for paragraph in re.split(r"\n(?=\d+\. )|\n\n", text):
            if "Reopen in Container" in paragraph:
                with self.subTest(paragraph=paragraph[:60]):
                    self.assertIn(warning, paragraph.split("Reopen in Container", 1)[0])
        self.assertEqual("", unresolved(ROOT, warning[1:-1]))

    def test_quick_start_names_the_organisation_ca_step_before_the_container(self):
        text = README.read_text(encoding="utf-8")
        quick = text.split("\n## Quick start\n", 1)[1].split("\n## ", 1)[0]
        self.assertIn("(.devcontainer/certs/README.md)", quick)
        self.assertLess(quick.index("(.devcontainer/certs/README.md)"), quick.index("open the Dev Container"))
        self.assertEqual("", unresolved(ROOT, ".devcontainer/certs/README.md"))

    def test_reader_facing_text_says_linux_not_host(self):
        text = re.sub(r"`[^`]*`", "", README.read_text(encoding="utf-8"))
        self.assertNotRegex(text, r"Linux Host|Host \(Linux\)|\bHost\b")
        self.assertNotIn("use Zephyr directly", text)

    def test_the_status_is_one_sentence_under_the_intro(self):
        text = README.read_text(encoding="utf-8")
        intro = text.split("\n## ", 1)[0]
        self.assertNotIn("\n## Status and limits", text)
        self.assertIn("not production-qualified", intro)
        self.assertIn("](docs/component-readiness.md)", intro)

    def test_the_documentation_map_holds_the_status_details_once(self):
        docs = (ROOT / "docs" / "README.md").read_text(encoding="utf-8")
        section = docs.split("\n## Status and limits\n", 1)[1].split("\n## ", 1)[0]
        self.assertNotIn("README.md#status-and-limits", section)
        self.assertIn("pin a source revision", section)

    # The map links the three guides split out of the product composition guide in #703.
    def test_the_map_links_the_product_guides_and_they_exist(self):
        docs = ROOT / "docs" / "README.md"
        targets = [t.partition("#")[0] for t in links_of(docs.read_text(encoding="utf-8"))]
        for wanted in ("product-dependencies.md", "third-party-code.md", "product-release.md"):
            with self.subTest(wanted=wanted):
                self.assertIn(wanted, targets)
                self.assertEqual("", unresolved(docs.parent, wanted))

    # README and map link both starts of a product: the application template and the Core product sample.
    def test_readme_and_map_link_both_starts_of_a_product_and_they_exist(self):
        for page, prefix in ((README, ""), (ROOT / "docs" / "README.md", "../")):
            targets = links_of(page.read_text(encoding="utf-8"))
            for wanted in ("templates/product/README.md", "samples/core_product/README.md"):
                with self.subTest(page=page.name, wanted=wanted):
                    self.assertIn(prefix + wanted, targets)
                    self.assertEqual("", unresolved(page.parent, prefix + wanted))

    def test_ordinary_entry_point_text_passes(self):
        text = ("Crux is a reusable embedded software platform.\n"
                "Clone the repository and open it in the Dev Container.\n"
                "Products pin a source revision.\n")
        self.assertEqual([], findings(text))


if __name__ == "__main__":
    unittest.main()
