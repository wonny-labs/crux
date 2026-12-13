#!/usr/bin/env python3
"""Keep every citation of docs/product-composition.md resolving after its task sections left it.

Scripts, templates, tests and products copied from the templates cite the guide by anchor or by
section name. A product copy cites a pinned Crux revision, but a new copy and the scripts cite the
current page. So every cited anchor and section name must stay a heading of the page, and each
heading whose section went to a how-to page keeps one sentence that links the new home.
"""
import json
import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
GUIDE = REPO / "docs/product-composition.md"
FIXTURE = REPO / "tests/build/fixtures/docs_page_types.json"

# Old heading in the guide -> (page that now holds the section, anchor there or "" for the top).
STUBS = {
    "Composition": ("docs/product-dependencies.md", "composition"),
    "Keeping the Crux pin current": ("docs/product-dependencies.md", "keeping-the-crux-pin-current"),
    "Upgrades and security fixes": ("docs/product-dependencies.md", "upgrades-and-security-fixes"),
    "Crypto library pins": ("docs/product-dependencies.md", "crypto-library-pins"),
    "Taking a Zephyr patch release": ("docs/product-dependencies.md", "taking-a-zephyr-patch-release"),
    "Modifying third-party code": ("docs/third-party-code.md", ""),
    "Vendor branch": ("docs/third-party-code.md", "vendor-branch"),
    "Commercial editions": ("docs/third-party-code.md", "commercial-editions"),
    "Soft forks": ("docs/third-party-code.md", "soft-forks"),
    "Release": ("docs/product-release.md", "release-flow"),
    "Release bundle": ("docs/product-release.md", "release-bundle"),
}
# Sections that scripts cite by name and that stay whole in the guide.
KEPT = ("Identity", "SBOM", "Old name crux-pilot", "Keeping the token from the build", "Structure")
NEW_PAGES = ("docs/product-dependencies.md", "docs/third-party-code.md", "docs/product-release.md")


def slug(heading):
    """GitHub's anchor for a heading: lower case, punctuation dropped, spaces as hyphens."""
    text = heading.strip().lower().replace("`", "")
    return re.sub(r"[^a-z0-9 _-]", "", text).replace(" ", "-")


def headings(path):
    lines, fenced = [], False
    for line in Path(path).read_text().splitlines():
        if line.startswith("```"):
            fenced = not fenced
        elif not fenced and re.match(r"#{1,6} ", line):
            lines.append(line.split(" ", 1)[1].strip())
    return lines


def section_body(path, heading):
    """The lines under a heading, up to the next heading of any level."""
    body, inside, fenced = [], False, False
    for line in Path(path).read_text().splitlines():
        if line.startswith("```"):
            fenced = not fenced
        is_heading = not fenced and re.match(r"#{1,6} ", line)
        if is_heading:
            if inside:
                break
            inside = line.split(" ", 1)[1].strip() == heading
        elif inside:
            body.append(line)
    return [line for line in body if line.strip()]


def tracked_citations():
    """(file, anchor) for each `product-composition.md#anchor` in a tracked file."""
    out = subprocess.run(["git", "grep", "-I", "-o", "-E", r"product-composition\.md#[a-z0-9_-]+"],
                         cwd=REPO, capture_output=True, text=True).stdout
    found = []
    for line in out.splitlines():
        name, _, match = line.partition(":")
        if name == "tests/build/test_product_composition_split.py":
            continue
        found.append((name, match.split("#", 1)[1]))
    return found


def named_citations():
    """(file, name) for each section that a tracked file names in quotes next to the guide's path."""
    names = subprocess.run(["git", "grep", "-l", "product-composition.md"], cwd=REPO,
                           capture_output=True, text=True).stdout.split()
    found = []
    for name in names:
        if name == "tests/build/test_product_composition_split.py":
            continue
        try:
            text = " ".join((REPO / name).read_text().split())
        except (UnicodeDecodeError, IsADirectoryError):
            continue
        for match in re.finditer(r'product-composition\.md[,\s(]{0,3}(?:section )?"([A-Z][A-Za-z -]{2,60})"', text):
            found.append((name, match.group(1)))
        for match in re.finditer(r'"([A-Z][A-Za-z -]{2,60})" in docs/product-composition\.md', text):
            found.append((name, match.group(1)))
    return found


class CitedAnchorsResolveTest(unittest.TestCase):
    def test_every_cited_anchor_is_a_heading_of_the_guide(self):
        anchors = {slug(heading) for heading in headings(GUIDE)}
        missing = [(name, anchor) for name, anchor in tracked_citations() if anchor not in anchors]
        self.assertEqual([], missing)

    def test_every_section_cited_by_name_is_a_heading_of_the_guide(self):
        cited = named_citations()
        self.assertIn("Identity", {section for _, section in cited})
        self.assertIn("Keeping the token from the build", {section for _, section in cited})
        names = set(headings(GUIDE))
        self.assertEqual([], [(name, section) for name, section in cited if section not in names])

    def test_the_kept_sections_stay_whole(self):
        for heading in KEPT:
            with self.subTest(heading=heading):
                self.assertIn(heading, headings(GUIDE))
                self.assertGreater(len(section_body(GUIDE, heading)), 1, "a kept section is not a stub")


class MovedHeadingsLeaveAStubTest(unittest.TestCase):
    def test_each_moved_heading_keeps_one_sentence_and_a_link_to_its_home(self):
        for heading, (page, anchor) in STUBS.items():
            with self.subTest(heading=heading):
                body = section_body(GUIDE, heading)
                self.assertEqual(1, len(body), body)
                target = Path(page).name + (f"#{anchor}" if anchor else ")")
                self.assertIn(target, body[0])

    def test_each_stub_link_resolves_on_its_new_page(self):
        for heading, (page, anchor) in STUBS.items():
            with self.subTest(heading=heading):
                self.assertTrue((REPO / page).is_file(), page)
                if anchor:
                    self.assertIn(anchor, {slug(h) for h in headings(REPO / page)})

    def test_links_from_the_new_pages_back_to_the_guide_resolve(self):
        anchors = {slug(heading) for heading in headings(GUIDE)}
        for page in NEW_PAGES:
            for anchor in re.findall(r"product-composition\.md#([a-z0-9_-]+)", (REPO / page).read_text()):
                with self.subTest(page=page, anchor=anchor):
                    self.assertIn(anchor, anchors)


RELEASE_PAGE = REPO / "docs/product-release.md"
PREFLIGHT = "Release preflight"
# Headings whose steps freeze, tag or build a release: the preflight comes before each.
RELEASE_STEPS = ("Release flow", "Build path", "Release bundle")
# Destinations that the preflight must link, as written relative to docs/.
PREFLIGHT_TARGETS = (
    "../templates/product/RELEASE.md",  # the release record checklist a product copies
    "../templates/product/README.md#make-a-product-build",  # the template's product-build rules
    "product-composition.md#sbom",  # the SBOM prerequisites
)


def preflight_links():
    body = "\n".join(section_body(RELEASE_PAGE, PREFLIGHT))
    return re.findall(r"\]\(([^)\s]+)\)", body)


class ReleasePreflightTest(unittest.TestCase):
    def test_the_preflight_comes_before_the_freeze_tag_and_build_steps(self):
        names = headings(RELEASE_PAGE)
        self.assertIn(PREFLIGHT, names)
        for step in RELEASE_STEPS:
            with self.subTest(step=step):
                self.assertLess(names.index(PREFLIGHT), names.index(step))

    def test_the_preflight_links_the_checklist_the_build_rules_and_the_sbom_prerequisites(self):
        links = preflight_links()
        for target in PREFLIGHT_TARGETS:
            with self.subTest(target=target):
                self.assertIn(target, links)

    def test_each_preflight_link_resolves_to_a_file_and_anchor(self):
        links = [link for link in preflight_links() if not link.startswith(("http:", "https:"))]
        self.assertTrue(links)
        for link in links:
            with self.subTest(link=link):
                path, _, anchor = link.partition("#")
                target = (RELEASE_PAGE.parent / path).resolve() if path else RELEASE_PAGE
                self.assertTrue(target.is_file(), target)
                if anchor:
                    self.assertIn(anchor, {slug(h) for h in headings(target)})


def intro(path):
    """The text of a page before its first second-level heading."""
    return Path(path).read_text().split("\n## ", 1)[0]


class ConditionsOfUseTest(unittest.TestCase):
    """The guide's provisional status stays where a reader uses the practice."""

    def test_each_how_to_page_states_the_provisional_status_at_its_top(self):
        for page in ("docs/product-dependencies.md", "docs/product-release.md"):
            with self.subTest(page=page):
                text = intro(REPO / page).lower()
                self.assertIn("provisional until the first products have tried it", text)
                self.assertIn("no product release has been made", text)
                self.assertIn("product-composition.md#limits", text)

    def test_the_release_page_states_the_signing_limit_at_its_top(self):
        self.assertIn("signing", intro(RELEASE_PAGE).lower())

    def test_the_limit_on_an_https_purl_links_the_sbom_section(self):
        line = next(line for line in GUIDE.read_text().splitlines()
                    if "purl on an `https://` URL" in line and line.startswith("- A vendor project"))
        self.assertIn("](#sbom)", line)


class PageTypesTest(unittest.TestCase):
    def test_each_page_has_one_recorded_type(self):
        types = json.loads(FIXTURE.read_text())["types"]
        self.assertEqual("reference", types["docs/product-composition.md"])
        for page in NEW_PAGES:
            with self.subTest(page=page):
                self.assertEqual("how-to", types.get(page))


if __name__ == "__main__":
    unittest.main()
