#!/usr/bin/env python3
"""Stop history from piling up in current-state pages.

Section 5 of docs/documentation-guidelines.md keeps provenance, dates and the
results of runs out of current-state pages (entry, tutorial, how-to, reference
and explanation). test_docs_page_types.py counts change narrative; this test
counts three more markers on the same pages:

- issue: an issue or pull request reference (#N, "PR N", "issue N" or a link to
  an issue or pull request of the repository);
- date: an ISO 8601 calendar date (YYYY-MM-DD);
- run: the narration of a run: a Results, Mutations, Local run, After review or
  Acceptance criteria heading, a pass count, a commit hash, a killed mutation.

One form of issue link stays allowed, so that a page can point at the open
issue behind an open item: the words "tracked in" followed by
[#N](https://github.com/wonny-labs/crux/issues/N), with the same N twice. The
test cannot see whether the issue is open; review checks that.

Dated pages (records, decisions, plans, history, evidence and docs/baseline.md),
templates, change log files and the sections headed Migration notes, Change log,
Changelog, Release notes or Revision history are not counted.

fixtures/docs_history_markers.json is the baseline of existing offenders. Its
counts must equal the counts found: a page with more markers fails, and so does
an entry whose page has fewer, so the baseline only ever shrinks. Lower or
remove the entry in the change that fixes the page.
"""

import json
import re
import unittest
from pathlib import Path

from test_docs_page_types import (CODE_SPAN, CURRENT_TYPES, FENCE, HEADING, ROOT, load_fixture, page_type,
                                  scanned_pages)

BASELINE = Path(__file__).resolve().parent / "fixtures" / "docs_history_markers.json"

# rule name -> where the topic belongs (documentation guidelines, section 3).
RULES = {
    "issue": "which issue or pull request delivered something: the pull request and the issue; "
             "an open item may say 'tracked in [#N](https://github.com/wonny-labs/crux/issues/N)'",
    "date": "the date of a change or a run: the pull request, a record or docs/history/",
    "run": "the results of a run: the pull request, the issue or a dated record",
}

REPOSITORY = r"https://github\.com/wonny-labs/crux/"
LINK = re.compile(r"\[([^\]]*)\]\(([^)\s]*)[^)]*\)")
ISSUE_URL = re.compile(REPOSITORY + r"(?:issues|pull)/\d+")
OPEN_ITEM = re.compile(r"\btracked in \[#(\d+)\]\(" + REPOSITORY + r"issues/(\d+)\)", re.IGNORECASE)

MARKERS = (
    ("issue", re.compile(r"\b(?:[Ii]ssues?|PRs?|[Pp]ull requests?) #?\d+\b|(?<![\w&#/])(?<!PKCS )#\d+\b")),
    ("issue", ISSUE_URL),
    ("date", re.compile(r"\b20\d\d-(?:0[1-9]|1[0-2])-(?:0[1-9]|[12]\d|3[01])\b")),
    ("run", re.compile(
        r"\b\d+ (?:of \d+ )?(?:tests?|cases?|checks?|suites?) (?:passed|failed)\b|\b\d+ passed\b"
        r"|\bpassed locally\b|\b(?:commit|revision|head) [0-9a-f]{7,40}\b"
        r"|\bmutations? (?:was |were )?(?:killed|survived)\b",
        re.IGNORECASE)),
)
RUN_HEADING = re.compile(
    r"(?:(?:test |run |local )?results|mutations?|mutation (?:tests?|testing|results)"
    r"|local runs?|after review|acceptance criteria\b.*)",
    re.IGNORECASE)
EXEMPT_HEADING = re.compile(r"migration notes|change ?log|release notes|revision history", re.IGNORECASE)
EXEMPT_FILE = re.compile(r"(?:CHANGELOG|CHANGES|RELEASE[-_]?NOTES)[^/]*\.md$", re.IGNORECASE)


def _strip_links(prose, found, number):
    """Count links to issues and pull requests, and keep only the text of other links."""
    def replace(match):
        if ISSUE_URL.match(match.group(2)):
            found.append(("issue", number, match.group(0)))
            return " "
        return match.group(1)
    return LINK.sub(replace, prose)


def _strip_open_items(prose):
    return OPEN_ITEM.sub(lambda m: " " if m.group(1) == m.group(2) else m.group(0), prose)


def findings(path, text, kind):
    """Return (rule, line number, matched text) for a page of the given type."""
    if kind not in CURRENT_TYPES or EXEMPT_FILE.search(path):
        return []
    found = []
    in_fence = False
    exempt_section = 0  # heading level of an open change log section
    for number, line in enumerate(text.splitlines(), start=1):
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        heading = HEADING.match(line)
        if heading:
            level = len(heading.group(1))
            if exempt_section and level <= exempt_section:
                exempt_section = 0
            title = re.sub(r"^\d+(?:\.\d+)*\.?\s+", "", heading.group(2).strip().rstrip("#").strip())
            if not exempt_section and EXEMPT_HEADING.search(title):
                exempt_section = level
            if not exempt_section and RUN_HEADING.fullmatch(title):
                found.append(("run", number, title))
        if exempt_section:
            continue
        prose = _strip_links(_strip_open_items(CODE_SPAN.sub("", line)), found, number)
        for rule, pattern in MARKERS:
            for match in pattern.finditer(prose):
                found.append((rule, number, match.group(0)))
    return found


def baseline_problems(actual, baseline, lines=None):
    """Compare marker counts per page and rule with the baseline; both must be equal."""
    lines = lines or {}
    problems = []
    for path in sorted(set(actual) | set(baseline)):
        got, limit = actual.get(path, {}), baseline.get(path, {})
        for rule in sorted(set(got) | set(limit)):
            count, allowed = got.get(rule, 0), limit.get(rule, 0)
            if count > allowed:
                where = lines.get(path, {}).get(rule, [])
                problems.append(f"{path}: {count} '{rule}' markers, baseline {allowed} ({RULES.get(rule, rule)})"
                                + (f"; lines {', '.join(where)}" if where else ""))
            elif count < allowed:
                action = f"lower the baseline to {count}" if count else "remove the entry"
                problems.append(f"{path}: {count} '{rule}' markers, baseline {allowed}: {action} "
                                f"in fixtures/docs_history_markers.json")
    return problems


class FindsHistoryMarkers(unittest.TestCase):
    def rules(self, line, kind="reference", path="docs/x.md"):
        return [r for r, _, _ in findings(path, line, kind)]

    def test_issue_and_pull_request_references(self):
        for line in ("Delivered in #185.", "See PR #291 for the review.",
                     "[#220](https://github.com/wonny-labs/crux/pull/220) added the probe",
                     "The issue https://github.com/wonny-labs/crux/issues/142 asked for it",
                     "Acceptance criteria (issue 190):"):
            with self.subTest(line=line):
                self.assertEqual(["issue"], self.rules(line))

    def test_iso_dates(self):
        for line in ("Measured on 2026-11-20.", "Decided 2026-12-01 in review"):
            with self.subTest(line=line):
                self.assertEqual(["date"], self.rules(line))

    def test_run_result_narration(self):
        for line in ("## Results", "### Mutations", "## Acceptance criteria of #185",
                     "#### Local run", "All 42 tests passed.", "12 of 12 checks passed on the branch",
                     "Run at commit 3f2a9c1 on the bench", "Each mutation was killed by a test"):
            with self.subTest(line=line):
                rules = self.rules(line)
                self.assertIn("run", rules)

    def test_open_item_link_is_allowed(self):
        line = ("Client certificates are unsupported, tracked in "
                "[#412](https://github.com/wonny-labs/crux/issues/412).")
        self.assertEqual([], self.rules(line))
        self.assertEqual([], self.rules("Tracked in [#7](https://github.com/wonny-labs/crux/issues/7)"))

    def test_open_item_form_is_exact(self):
        # A pull request, a mismatched number or a bare number is not the open-item form.
        for line in ("tracked in [#412](https://github.com/wonny-labs/crux/pull/412)",
                     "tracked in [#412](https://github.com/wonny-labs/crux/issues/413)",
                     "tracked in #412",
                     "[#412](https://github.com/wonny-labs/crux/issues/412) tracks it"):
            with self.subTest(line=line):
                self.assertEqual(["issue"], self.rules(line))

    def test_text_that_is_not_history(self):
        text = ("## Result\nThe page opens with its conclusion.\n"
                "Build with `west build -b <board>`.\n"
                "The certificate is valid from `2026-01-01T00:00:00Z`: a literal value goes in a code span.\n"
                "See [section 5](#5-current-state-only) and [the guide](guide.md#3-steps).\n"
                "Read the [record](research/2026-11-20-probe.md) for the run.\n"
                "Colour `#123456` and the entity &#8212; are not issues.\n"
                "Do not choose PKCS #7 or PKCS #12.\n"
                "The result is a handle; results are returned in order.\n"
                "The test passes when the handle is valid.\n"
                "```\nMerged in #12 on 2026-01-01\n## Results\n```\n"
                "Use version 2.4 and port 8443.\n")
        self.assertEqual([], findings("docs/x.md", text, "reference"))

    def test_only_current_state_pages_are_checked(self):
        line = "Delivered in #185 on 2026-11-20.\n## Results\n"
        for kind in ("record", "decision", "plan", "history", "evidence", "template"):
            with self.subTest(kind=kind):
                self.assertEqual([], findings("docs/x.md", line, kind))
        for kind in sorted(CURRENT_TYPES):
            with self.subTest(kind=kind):
                self.assertEqual(3, len(findings("docs/x.md", line, kind)))

    def test_change_log_sections_and_files_are_exempt(self):
        text = ("# Contract\n## Migration notes\nQueue removed in #12 on 2026-01-01.\n"
                "### Detail\nStill notes: #13.\n## Limits\nSee #14.\n")
        self.assertEqual([("issue", 7, "#14")], findings("docs/x.md", text, "reference"))
        for heading in ("Change log", "Changelog", "Release notes", "Revision history"):
            with self.subTest(heading=heading):
                self.assertEqual([], findings("docs/x.md", f"## {heading}\n#12 on 2026-01-01\n", "how-to"))
        self.assertEqual([], findings("docs/CHANGELOG.md", "#12 on 2026-01-01", "reference"))

    def test_record_folders_are_exempt_by_type(self):
        types = {}
        for path in ("docs/decisions/adr-1.md", "docs/evidence/a/b.md", "docs/research/x.md",
                     "docs/history/x.md", "docs/plans/x.md"):
            with self.subTest(path=path):
                self.assertNotIn(page_type(path, types), CURRENT_TYPES)


class BaselineOnlyShrinks(unittest.TestCase):
    def test_a_new_marker_fails(self):
        problems = baseline_problems({"docs/a.md": {"issue": 3}}, {"docs/a.md": {"issue": 2}})
        self.assertEqual(1, len(problems))
        self.assertIn("3 'issue' markers, baseline 2", problems[0])

    def test_a_page_without_entry_fails(self):
        self.assertEqual(1, len(baseline_problems({"docs/a.md": {"date": 1}}, {})))

    def test_a_stale_entry_fails(self):
        problems = baseline_problems({"docs/a.md": {"issue": 1}}, {"docs/a.md": {"issue": 2}})
        self.assertEqual(1, len(problems))
        self.assertIn("lower the baseline to 1", problems[0])
        problems = baseline_problems({}, {"docs/gone.md": {"run": 4}})
        self.assertEqual(1, len(problems))
        self.assertIn("remove", problems[0])

    def test_matching_counts_pass(self):
        self.assertEqual([], baseline_problems({"docs/a.md": {"issue": 2, "date": 1}},
                                               {"docs/a.md": {"issue": 2, "date": 1}}))


class RepositoryMatchesBaseline(unittest.TestCase):
    def test_baseline_uses_known_rules_and_positive_counts(self):
        baseline = json.loads(BASELINE.read_text(encoding="utf-8"))
        for path, limits in baseline.items():
            for rule, number in limits.items():
                with self.subTest(path=path, rule=rule):
                    self.assertIn(rule, RULES)
                    self.assertGreater(number, 0)

    def test_current_state_pages_match_the_baseline(self):
        types = load_fixture()["types"]
        actual, lines = {}, {}
        for path in scanned_pages():
            kind = page_type(path, types)
            text = (ROOT / path).read_text(encoding="utf-8")
            for rule, number, match in findings(path, text, kind):
                actual.setdefault(path, {})[rule] = actual.get(path, {}).get(rule, 0) + 1
                lines.setdefault(path, {}).setdefault(rule, []).append(f"{number}: '{match}'")
        baseline = json.loads(BASELINE.read_text(encoding="utf-8"))
        problems = baseline_problems(actual, baseline, lines)
        self.assertEqual([], problems, "\n" + "\n".join(problems))


if __name__ == "__main__":
    unittest.main()
