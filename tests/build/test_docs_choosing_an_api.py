"""docs/choosing-an-api.md stays a short rule page; the contracts hold the detail.

The page answers where each kind of product code goes. Freeze detail, decision codes and
source line references live on the contract pages of the components they describe.
"""
import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
PAGE = REPO / "docs/choosing-an-api.md"
FENCE = re.compile(r"^\s*(```|~~~)")
CODE_SPAN = re.compile(r"`[^`]*`")


def read(relative):
    return (REPO / relative).read_text(encoding="utf-8")


def flat(relative):
    return " ".join(read(relative).split())


def prose(text):
    """Return the text outside code fences and code spans."""
    lines, in_fence = [], False
    for line in text.splitlines():
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        if not in_fence:
            lines.append(CODE_SPAN.sub("", line))
    return "\n".join(lines)


def slug(heading):
    """GitHub's anchor for a Markdown heading."""
    text = re.sub(r"[^\w\- ]", "", heading.strip().lower())
    return text.replace(" ", "-")


def anchors(text):
    return {slug(match.group(1)) for match in re.finditer(r"^#{1,6}\s+(.*)$", text, re.MULTILINE)}


class RulePageTest(unittest.TestCase):
    def setUp(self):
        self.text = PAGE.read_text(encoding="utf-8")

    def test_the_three_question_rule_comes_first(self):
        headings = re.findall(r"^## (.*)$", self.text, re.MULTILINE)
        self.assertEqual("The rule: three questions", headings[0])

    def test_no_source_line_reference_remains(self):
        self.assertEqual([], re.findall(r"`[^`\s]+:\d+(?:-\d+)?`", self.text))

    def test_no_decision_code_remains(self):
        self.assertEqual([], re.findall(r"\b(?:P[1-4]|O4|O5|R3|D4|D10)\b", prose(self.text)))

    def test_reader_text_calls_the_environment_linux(self):
        self.assertNotRegex(prose(self.text), r"\bHost\b")

    def test_no_previous_platform_is_named(self):
        self.assertNotRegex(self.text, r"(?i)freertos|lwip")

    def test_each_common_need_names_the_facility_in_each_environment(self):
        rows = {line.split("|")[1].strip(): line for line in self.text.splitlines() if line.startswith("| ")}
        for need in ("Threads", "Locks", "Message queues", "Timers", "Networking", "Serial ports"):
            with self.subTest(need=need):
                self.assertIn(need, rows)
                self.assertIn("https://docs.zephyrproject.org/", rows[need])
                self.assertIn("https://man7.org/linux/man-pages/", rows[need])

    def test_the_frozen_section_links_the_thread_sync_and_serial_contracts(self):
        section = self.text[self.text.index("## Frozen for new product code"):]
        section = section[:section.index("\n## ", 1)]
        self.assertIn("thread-sync.md#freeze-for-new-product-code", section)
        self.assertIn("serial-contract.md", section)


class AnchorTest(unittest.TestCase):
    def test_every_cited_anchor_of_the_page_resolves(self):
        names = anchors(PAGE.read_text(encoding="utf-8"))
        files = subprocess.check_output(["git", "-C", str(REPO), "grep", "-l", "choosing-an-api.md#"],
                                        text=True).split()
        cited = set()
        for name in files:
            cited.update(re.findall(r"choosing-an-api\.md#([\w-]+)", read(name)))
        self.assertTrue(cited)
        self.assertEqual(set(), cited - names)

    def test_the_public_headers_cite_only_the_page_path(self):
        for name in ("thread", "sync", "serial", "gpio", "i2c", "spi"):
            header = read(f"components/{name}/include/crux/{name}.h")
            warning = next(line for line in header.splitlines() if line.startswith("#warning"))
            self.assertIn("docs/choosing-an-api.md\"", warning)


class ContractsHoldTheMovedRulesTest(unittest.TestCase):
    def test_thread_sync_holds_the_freeze_detail(self):
        text = flat("docs/thread-sync.md")
        self.assertIn("## Freeze for new product code", read("docs/thread-sync.md"))
        for needle in ("no new features and no real-time extension", "adds no promise and removes none",
                       "decide scheduling", "O4", "R3", "D10", "Do not size product threads or locks",
                       "no option to change them", "the priority is ignored",
                       "never gives one thread a larger or smaller stack", "O5"):
            with self.subTest(needle=needle):
                self.assertIn(needle, text)

    def test_serial_holds_its_separate_decision(self):
        self.assertIn("decided separately", flat("docs/serial-contract.md"))

    def test_build_b_is_exempt_from_the_include_check_only(self):
        text = flat("docs/thread-sync.md")
        exempt = text[text.index("**Who is exempt.**"):text.index("**How it is checked.**")]
        self.assertIn("D10", exempt)
        self.assertRegex(exempt, r"Build B.{0,300}?is exempt from the domain include check")
        self.assertNotRegex(exempt, r"[Tt]he checks exempt")
        self.assertRegex(exempt, r"opt-in (?:header )?warning still applies to Build B")

    def test_only_the_spi_contract_names_an_spi_backplane(self):
        self.assertIn("SPI backplane or other bus I/O", flat("docs/spi-contract.md"))
        for name, wording in (("gpio", "including pin I/O on any board or backplane"),
                              ("i2c", "including any I2C bus I/O")):
            text = flat(f"docs/{name}-contract.md")
            with self.subTest(name=name):
                self.assertNotIn("SPI backplane", text)
                self.assertIn(wording, text)

    def test_gpio_i2c_and_spi_hold_the_removal_plan(self):
        for name, spec in (("gpio", "gpio_dt_spec"), ("i2c", "i2c_dt_spec"), ("spi", "spi_dt_spec")):
            text = flat(f"docs/{name}-contract.md")
            with self.subTest(name=name):
                self.assertIn("first tag", text)
                self.assertIn("next tagged release", text)
                self.assertIn("neither is done", text)
                self.assertIn(f"Do not build on `crux::{name}`", text)
                self.assertIn(spec, text)


if __name__ == "__main__":
    unittest.main()
