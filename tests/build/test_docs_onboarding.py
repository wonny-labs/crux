#!/usr/bin/env python3
"""Pin the onboarding structure that docs/documentation-guidelines.md sets.

Getting started sets up the environment, the tutorial offers Part A (Linux) or
Part B (native_sim) as first runs, then Part C (your board) with one table of supported boards, and every board
detail lives on one page under docs/boards/. Adding a board is one new page and
one row in docs/boards/README.md and in the tutorial's board table.
"""

import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs"
BOARDS = DOCS / "boards"
FIXTURE = Path(__file__).resolve().parent / "fixtures" / "docs_page_types.json"

# Commands and settings of a board procedure. They belong on a board page only.
BOARD_PROCEDURE = (
    "start-jlink-gdbserver",
    "JLinkGDBServer",
    "host.docker.internal",
    "-localhostonly",
)
# The Zephyr knowledge that the Zephyr path needs, each with its official page.
ZEPHYR_DOCS = "https://docs.zephyrproject.org/latest/"
ZEPHYR_PREREQUISITES = {
    "west": ZEPHYR_DOCS + "develop/west/index.html",
    "Kconfig": ZEPHYR_DOCS + "build/kconfig/index.html",
    "devicetree": ZEPHYR_DOCS + "build/dts/index.html",
    "board targets": ZEPHYR_DOCS + "hardware/porting/board_porting.html#board-terminology",
}
# The two first-success steps of the tutorial. getting-started.md (the normal path) and build.md link these anchors;
# README.md and docs/README.md will link them (#704).
FIRST_SUCCESS = {
    "linux": "2-run-hello-crux-on-linux",
    "zephyr": "7-run-hello-crux-on-native_sim",
}
# The markers that the EVKB board page itself holds.
EVKB_PAGE_MARKERS = tuple(marker for marker in BOARD_PROCEDURE if marker != "host.docker.internal")


def read(path):
    return path.read_text(encoding="utf-8")


def board_pages():
    return sorted(p for p in BOARDS.glob("*.md") if p.name != "README.md")


def section(text, heading):
    """Return the text under a heading, up to the next heading of the same or a higher level."""
    lines = text.splitlines()
    for index, line in enumerate(lines):
        match = re.match(r"^(#{1,6})\s+(.*)", line)
        if match and match.group(2).strip() == heading:
            level = len(match.group(1))
            body = []
            for rest in lines[index + 1:]:
                other = re.match(r"^(#{1,6})\s", rest)
                if other and len(other.group(1)) <= level:
                    break
                body.append(rest)
            return "\n".join(body)
    raise AssertionError(f"no heading {heading!r}")


class BoardPages(unittest.TestCase):
    def test_there_is_a_board_index_and_at_least_one_board_page(self):
        self.assertTrue((BOARDS / "README.md").is_file())
        self.assertIn(BOARDS / "mimxrt1060_evkb.md", board_pages())

    def test_the_index_has_one_row_per_board_page(self):
        index = read(BOARDS / "README.md")
        for page in board_pages():
            rows = [line for line in index.splitlines()
                    if line.startswith("|") and f"]({page.name})" in line]
            self.assertEqual(1, len(rows), page.name)

    def test_each_board_page_has_the_standard_sections(self):
        for page in board_pages():
            text = read(page)
            for heading in ("Board target", "Switches and jumpers", "Probe and connection",
                            "Flash and debug", "Recovery", "Board image profiles",
                            "Known limits"):
                self.assertRegex(text, rf"(?m)^## {heading}$", f"{page.name}: {heading}")

    def test_board_pages_have_page_types(self):
        types = json.loads(read(FIXTURE))["types"]
        self.assertEqual("reference", types.get("docs/boards/README.md"))
        for page in board_pages():
            self.assertEqual("how-to", types.get(page.relative_to(ROOT).as_posix()), page.name)


class Tutorial(unittest.TestCase):
    def setUp(self):
        self.text = read(DOCS / "tutorial.md")

    def test_three_parts_in_order(self):
        headings = re.findall(r"(?m)^## (Part [A-Z]\. .*)$", self.text)
        self.assertEqual(["Part A. Linux", "Part B. Zephyr", "Part C. Run on your board"],
                         headings)

    def test_the_intro_offers_either_part_a_or_part_b(self):
        # After the shared set-up the reader chooses Linux or Zephyr; neither part needs the other.
        intro = self.text[:self.text.index("## Prerequisites and the Dev Container")]
        self.assertNotIn("one path", intro)
        self.assertIn("(#part-a-linux)", intro)
        self.assertIn("(#part-b-zephyr)", intro)
        self.assertIn("a Linux product environment is not yet implemented", " ".join(intro.split()))
        part_b_intro = section(self.text, "Part B. Zephyr")
        part_b_intro = part_b_intro[:part_b_intro.index("### 6.")]
        self.assertIn("needs none of the Part A steps", " ".join(part_b_intro.split()))

    def test_the_zephyr_steps_do_not_point_back_to_part_a(self):
        # A reader who starts with Part B never needs a Part A step.
        body = section(self.text, "Part B. Zephyr")
        for step in range(1, 6):
            self.assertIsNone(re.search(rf"\bstep {step}\b", body), f"step {step}")

    def test_the_first_successes_are_two_steps_that_open_with_command_and_output(self):
        # Each first success shows what to expect at the start of its step, before any explanation.
        anchors = []
        for heading, expected in (("2. Run Hello Crux on Linux", "CRUX_HELLO_READY composition=host"),
                                  ("7. Run Hello Crux on native_sim", "CRUX_HELLO_READY composition=zephyr")):
            body = section(self.text, heading)
            before_command = body[:body.index("```sh")]
            self.assertIn("Expected output", before_command, heading)
            self.assertIn(expected, before_command, heading)
            anchors.append(re.sub(r"[^a-z0-9_ -]", "", heading.lower()).replace(" ", "-"))
        self.assertEqual(list(FIRST_SUCCESS.values()), anchors)
        self.assertEqual(2, len(set(anchors)))

    def test_each_first_success_states_its_set_up_step_before_the_command(self):
        # Readers arrive at the first successes through deep links that skip the check step before them,
        # so each step names the bootstrap step it needs and links the step that checks it.
        for heading, check_anchor, needed in (
                ("2. Run Hello Crux on Linux", "#1-check-that-the-linux-build-is-ready", "`host`"),
                ("7. Run Hello Crux on native_sim", "#6-check-that-the-zephyr-workspace-is-ready", "`zephyr`")):
            body = section(self.text, heading)
            before_command = body[:body.index("```sh")]
            self.assertIn(f"]({check_anchor})", before_command, heading)
            self.assertIn(needed, before_command, heading)

    def test_the_first_zephyr_run_needs_no_board(self):
        body = section(self.text, "7. Run Hello Crux on native_sim")
        self.assertIn("The physical board is optional", body)

    def test_part_b_opens_with_the_zephyr_prerequisites(self):
        # The Zephyr path names what the reader must know and links the official page; Crux does not teach Zephyr.
        body = section(self.text, "Part B. Zephyr")
        first_step = body.index("### 6.")
        intro = body[:first_step]
        for topic, page in ZEPHYR_PREREQUISITES.items():
            self.assertIn(page, intro, topic)

    def test_the_shortened_zephyr_steps_link_the_official_pages(self):
        for heading, page in (("10. Run every Zephyr sample with Twister", "develop/twister/index.html"),
                              ("11. Change a Zephyr build", "build/kconfig/setting.html")):
            self.assertIn(ZEPHYR_DOCS + page, section(self.text, heading), heading)
        # The Crux commands of step 11 stay.
        step = section(self.text, "11. Change a Zephyr build")
        for command in ("templates/product/app/boards/native_sim_native_64.conf", "-DCONFIG_BOOT_BANNER=n",
                        "-DEXTRA_CONF_FILE=$PWD/build/no-banner.conf", "-t menuconfig",
                        "tests/time/zephyr/boards/native_sim_no_rtc.overlay", "zephyr.dts", ".config"):
            self.assertIn(command, step)

    def test_part_c_opens_with_the_no_board_line(self):
        body = section(self.text, "Part C. Run on your board").strip()
        self.assertTrue(body.startswith("No board"), body[:80])

    def test_the_board_table_has_one_row_per_board_page(self):
        body = section(self.text, "Part C. Run on your board")
        self.assertIn("| Board | `-b` target | Probe | Board guide |", body)
        for page in board_pages():
            rows = [line for line in body.splitlines()
                    if line.startswith("|") and f"](boards/{page.name})" in line]
            self.assertEqual(1, len(rows), page.name)
        self.assertIn("component-readiness.md", body)

    def test_part_c_links_the_board_page_that_owns_its_commands(self):
        # A tutorial may repeat the commands it runs; the board page owns them.
        body = section(self.text, "Part C. Run on your board")
        self.assertIn("](boards/mimxrt1060_evkb.md#flash-and-debug)", body)


class RunFromRepositoryRoot(unittest.TestCase):
    """Repository commands run from the repository root, where the VS Code terminal opens."""

    PAGES = (
        DOCS / "tutorial.md",
        DOCS / "rt1060-mbed-management-image.md",
        DOCS / "emmc-reliance-physical-gate.md",
        ROOT / "samples" / "README.md",
        ROOT / "samples" / "hello_crux" / "README.md",
        ROOT / "samples" / "file" / "basic" / "README.md",
        ROOT / "samples" / "time" / "shell" / "README.md",
        ROOT / "samples" / "networking" / "echo_client" / "README.md",
        ROOT / "tests" / "time_periodic" / "README.md",
    )

    def test_no_command_reaches_the_repository_from_the_workspace_root(self):
        for page in self.PAGES:
            text = read(page)
            for path in ("crux-pilot/samples", "crux-pilot/tests"):
                self.assertNotIn(path, text, page.relative_to(ROOT))
            self.assertNotIn("west workspace root", text, page.relative_to(ROOT))

    def test_the_tutorial_names_one_folder(self):
        text = read(DOCS / "tutorial.md")
        self.assertIn("`/workspace/crux`", text)
        self.assertIsNone(re.search(r"from `/workspace`", text))
        self.assertNotIn("| Folder | What it is | Run from here |", text)


class GettingStarted(unittest.TestCase):
    def test_wsl_section_turns_off_the_wayland_socket_mount(self):
        body = section(read(DOCS / "getting-started.md"), "3. Windows with WSL2")
        for needle in ("Dev › Containers: Mount Wayland Socket", "user settings", "wayland-0",
                       "Dev Containers: Rebuild Container"):
            self.assertIn(needle, body)

    def test_holds_no_board_procedure_and_links_the_board_pages(self):
        text = read(DOCS / "getting-started.md")
        for marker in BOARD_PROCEDURE:
            self.assertNotIn(marker, text)
        body = section(text, "7. If you use a board")
        self.assertIn("boards/README.md", body)

    def test_the_normal_path_comes_before_every_exception(self):
        text = read(DOCS / "getting-started.md")
        normal = text.index("## The normal path")
        self.assertLess(normal, text.index("## 1. Use a Git clone"))
        body = section(text, "The normal path")
        for link in ("(#1-use-a-git-clone)", "(#2-folder-layout)", "(#6-the-dev-container-sets-itself-up)",
                     "(tutorial.md)"):
            self.assertIn(link, body)
        # Link targets such as #4-network-and-proxy-prerequisites are not text the reader reads.
        prose = re.sub(r"\]\([^)]*\)", lambda m: "]" + " " * (len(m.group(0)) - 1), text).lower()
        for exception in ("archive", "crux-pilot", "proxy", "sudo"):
            self.assertLess(normal, prose.index(exception), exception)

    def test_each_exception_lives_on_another_page_and_is_linked_from_its_old_place(self):
        text = read(DOCS / "getting-started.md")
        # The procedure of each exception is no longer on the entry page.
        for detail in ("git init -q", "HTTP_PROXY", "api.github.com", "--device-cgroup-rule",
                       "calls `sudo` itself"):
            self.assertNotIn(detail, text)
        moved = (
            ("1. Use a Git clone", "(tutorial.md#troubleshooting)", DOCS / "tutorial.md", "git init -q"),
            ("2. Folder layout", "(product-composition.md#old-name-crux-pilot)", DOCS / "product-composition.md",
             "scripts/bootstrap-zephyr.sh"),
            ("4. Network and proxy prerequisites", "(build.md#network-behind-a-proxy)", DOCS / "build.md",
             "HTTP_PROXY"),
            ("7. If you use a board", "(board-jlink-usbipd.md#the-dev-container-and-the-board)",
             DOCS / "board-jlink-usbipd.md", "--device-cgroup-rule"),
            ("7. If you use a board", "(board-jlink-usbipd.md#steps)", DOCS / "board-jlink-usbipd.md",
             "calls `sudo` itself"),
        )
        for heading, link, home, fact in moved:
            self.assertIn(link, section(text, heading), heading)
            self.assertIn(fact, read(home), home.name)

    def test_the_usb_warning_comes_before_the_reopen_step(self):
        body = section(read(DOCS / "getting-started.md"), "The normal path")
        reopen = body.index("Reopen in Container")
        for needle in ("`sudo`", "any USB device", "code you trust"):
            self.assertLess(body.index(needle), reopen, needle)

    def test_the_organisation_ca_step_comes_before_the_reopen_step(self):
        # The image build downloads through the proxy, so the CA must be in place before the first build.
        body = section(read(DOCS / "getting-started.md"), "The normal path")
        self.assertLess(body.index("(../.devcontainer/certs/README.md)"), body.index("Reopen in Container"))

    def test_other_reopen_steps_link_back_to_the_usb_warning(self):
        body = section(read(DOCS / "getting-started.md"), "2. Folder layout")
        self.assertIn("(#the-normal-path)", body)
        tutorial = section(read(DOCS / "tutorial.md"), "Prerequisites and the Dev Container")
        self.assertIn("(getting-started.md#the-normal-path)", tutorial)

    def test_the_normal_path_links_both_first_successes(self):
        body = section(read(DOCS / "getting-started.md"), "The normal path")
        for anchor in FIRST_SUCCESS.values():
            self.assertIn(f"(tutorial.md#{anchor})", body)
        self.assertIn("needs no board", body)

    def test_the_normal_path_offers_either_first_run_after_the_shared_set_up(self):
        body = section(read(DOCS / "getting-started.md"), "The normal path")
        set_up = body.index("(#6-the-dev-container-sets-itself-up)")
        self.assertLess(body.index("Reopen in Container"), set_up)
        items = re.split(r"(?m)^\s*- ", body[set_up:])
        linux = [item for item in items if f"(tutorial.md#{FIRST_SUCCESS['linux']})" in item]
        zephyr = [item for item in items if f"(tutorial.md#{FIRST_SUCCESS['zephyr']})" in item]
        self.assertEqual(1, len(linux))
        self.assertEqual(1, len(zephyr))
        self.assertNotEqual(linux, zephyr, "the two first runs are two choices")
        self.assertIn("either", body[set_up:].lower())
        # The Zephyr start links its workspace check and needs no Linux step.
        self.assertIn("(tutorial.md#6-check-that-the-zephyr-workspace-is-ready)", zephyr[0])
        for linux_anchor in ("#1-check-that-the-linux-build-is-ready", FIRST_SUCCESS["linux"]):
            self.assertNotIn(linux_anchor, zephyr[0])
        # The Linux start needs no Zephyr step and keeps the Linux scope at the point of choice.
        for zephyr_anchor in ("#6-check-that-the-zephyr-workspace-is-ready", FIRST_SUCCESS["zephyr"]):
            self.assertNotIn(zephyr_anchor, linux[0])
        self.assertIn("a Linux product environment is not yet implemented", " ".join(linux[0].split()))

    def test_the_zephyr_start_anchor_exists(self):
        headings = re.findall(r"(?m)^### (.*)$", read(DOCS / "tutorial.md"))
        anchors = {re.sub(r"[^a-z0-9_ -]", "", h.lower()).replace(" ", "-") for h in headings}
        self.assertIn("6-check-that-the-zephyr-workspace-is-ready", anchors)
        self.assertIn("1-check-that-the-linux-build-is-ready", anchors)

    def test_the_security_limit_stays_at_its_point_of_use(self):
        body = section(read(DOCS / "getting-started.md"), "7. If you use a board")
        # The board-host step keeps its condition of use: it needs sudo rights on the host.
        step = body[re.search(r"(?m)^2\. ", body).start():body.index("\n3. ")]
        self.assertIn("`sudo` rights", step)

    def test_the_dev_container_is_the_one_supported_route(self):
        text = read(DOCS / "getting-started.md")
        self.assertIn("(framework/native-setup.md)", section(text, "The normal path"))

    def test_reader_facing_text_says_linux(self):
        for page in ("getting-started.md", "tutorial.md"):
            text = read(DOCS / page)
            prose = re.sub(r"`[^`]*`", "", re.sub(r"(?ms)^(```|~~~).*?^\1", "", text))
            prose = re.sub(r"\]\([^)]*\)", "]", prose)
            self.assertNotIn("Linux Host", prose, page)
            self.assertIsNone(re.search(r"\bHost\b", prose), page)


class InteractiveNativeSimNextStep(unittest.TestCase):
    """After the first native_sim success, both first-run pages point to the interactive base image page."""

    LINK = "](framework/native-sim-interactive.md)"

    def test_the_link_resolves_from_docs(self):
        self.assertTrue((DOCS / "framework" / "native-sim-interactive.md").is_file())

    def test_the_tutorial_points_to_it_after_the_first_native_sim_run(self):
        body = section(read(DOCS / "tutorial.md"), "7. Run Hello Crux on native_sim")
        self.assertIn(self.LINK, body)
        self.assertLess(body.index("```sh"), body.index(self.LINK))
        self.assertIn("development only", " ".join(body.split()))

    def test_the_normal_path_points_to_it_after_the_first_native_sim_run(self):
        body = section(read(DOCS / "getting-started.md"), "The normal path")
        self.assertIn(self.LINK, body)
        self.assertLess(body.index(f"(tutorial.md#{FIRST_SUCCESS['zephyr']})"), body.index(self.LINK))
        self.assertIn("development only", " ".join(body.split()))


class ZephyrPrerequisitesAndLinks(unittest.TestCase):
    """Crux pages state the Zephyr knowledge they rely on and link the official page instead of teaching it."""

    def test_the_porting_guide_lists_the_zephyr_prerequisites(self):
        body = section(read(DOCS / "porting-to-a-new-board.md"), "2. Prerequisites and the test ladder")
        for topic, page in ZEPHYR_PREREQUISITES.items():
            self.assertIn(page, body, topic)

    def test_each_shortened_section_links_an_official_zephyr_page(self):
        for page, heading in (("porting-to-a-new-board.md", "3.1 Zephyr board support"),
                              ("shared-hardware-modules.md", "Sysbuild and MCUboot"),
                              ("framework/troubleshooting.md", "Zephyr builds, Twister and the pin")):
            self.assertIn(ZEPHYR_DOCS, section(read(DOCS / page), heading), page)

    def test_the_sysbuild_section_keeps_the_crux_consequence(self):
        body = section(read(DOCS / "shared-hardware-modules.md"), "Sysbuild and MCUboot")
        for needle in ("DT_HAS_<COMPAT>_ENABLED", "MCUboot's overlay", "Not verified",
                       "-DZEPHYR_EXTRA_MODULES", "v4.4.0"):
            self.assertIn(needle, body)


class BuildGuide(unittest.TestCase):
    def test_the_evkb_procedure_lives_on_the_board_page(self):
        text = read(DOCS / "build.md")
        for marker in BOARD_PROCEDURE:
            self.assertNotIn(marker, text)
        self.assertIn("boards/mimxrt1060_evkb.md", section(text, "RT1060-EVKB debugging"))
        board = read(BOARDS / "mimxrt1060_evkb.md")
        self.assertIn("scripts/macos/start-jlink-gdbserver.command", board)
        for marker in EVKB_PAGE_MARKERS:
            self.assertIn(marker, board)


class Guidelines(unittest.TestCase):
    def test_the_rule_is_recorded(self):
        text = read(DOCS / "documentation-guidelines.md")
        body = section(text, "6. Onboarding and board pages")
        for needle in ("getting-started.md", "tutorial.md", "docs/boards/", "family repositories"):
            self.assertIn(needle, body)
        # The framework is part of this repository; the former separate repository is not named.
        self.assertNotIn("crux-controller", body)

    def test_the_map_links_the_board_pages(self):
        self.assertIn("boards/README.md", read(DOCS / "README.md"))


if __name__ == "__main__":
    unittest.main()
