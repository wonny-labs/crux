# SPDX-License-Identifier: Apache-2.0
"""Checks of the setup pages: the facts in docs/framework/getting-started.md and docs/framework/troubleshooting.md that a
file of this repository can disprove.

They read files only. They do not start Docker, use the network or run the scripts. A statement about
how a tool behaves on a developer machine is not checked here: the page labels those.
"""

import os
import pathlib
import re
import subprocess
import tempfile
import unittest

import yaml

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
PAGE = ROOT / "docs" / "framework" / "getting-started.md"
TROUBLE = ROOT / "docs" / "framework" / "troubleshooting.md"
README = ROOT / "docs" / "framework" / "repository-readme.md"
TUTORIAL = ROOT / "docs" / "framework" / "tutorial.md"
# Getting started (PAGE) links Crux's Getting started for the Dev Container and the how-to for the route without it.
NATIVE = ROOT / "docs" / "framework" / "native-setup.md"
TOOLS = ROOT / "scripts" / "ci" / "requirements-tools.txt"
WORKFLOWS = ROOT / ".github" / "workflows"

# Pages of the documentation set that other changes add. A link to one of them resolves in the
# final tree, so a link check of this page does not insist on the file.
PLANNED_PAGES = {"docs/framework/README.md", "docs/framework/first-change.md", "docs/framework/reviewing.md"}

ONE_SHOT_TWISTER = (
    "west twister -p native_sim/native/64 -T crux/tests/framework "
    "--inline-logs --clobber-output -O twister-out-base"
)
# The same command as it reads from the repository root, where the tutorial runs it.
ROOT_TWISTER = ONE_SHOT_TWISTER.replace("crux/", "")


def read(path):
    return pathlib.Path(path).read_text()


def norm(text):
    """Collapse whitespace and line continuations so that a command compares by its words."""
    return " ".join(text.replace("\\", " ").split())


def headings(text):
    """(level, title, first line index of the body) of every heading outside a code fence."""
    found = []
    fenced = False
    for number, line in enumerate(text.splitlines()):
        if line.lstrip().startswith("```"):
            fenced = not fenced
            continue
        match = None if fenced else re.match(r"^(#{1,6}) (.+?)\s*$", line)
        if match:
            found.append((len(match.group(1)), match.group(2), number + 1))
    return found


def section(text, title):
    """The text of the heading `title` up to the next heading of the same or a higher level."""
    lines = text.splitlines()
    found = headings(text)
    for index, (level, name, start) in enumerate(found):
        if name == title:
            end = len(lines)
            for later_level, _, later_start in found[index + 1:]:
                if later_level <= level:
                    end = later_start - 1
                    break
            return "\n".join(lines[start - 1 - 1:end])
    raise AssertionError(f"no heading {title!r}")


def slug(title):
    plain = re.sub(r"[`*]", "", title).lower()
    return re.sub(r"[^\w\- ]", "", plain).replace(" ", "-")


def anchors(text):
    seen = {}
    result = set()
    for _, title, _ in headings(text):
        base = slug(title)
        count = seen.get(base, 0)
        seen[base] = count + 1
        result.add(base if count == 0 else f"{base}-{count}")
    return result


def code_blocks(text, language="bash"):
    return re.findall(r"```" + language + r"\n(.*?)```", text, re.DOTALL)


SKIPPED_FOLDERS = ("build", ".venv", "__pycache__", ".pytest_cache")


def files_with_carriage_return(root):
    """The text files of the repository that hold a CR byte.

    With Git, only the tracked files count: a runner or a developer machine also holds compiled
    Python files and build output that were never part of the repository. Without Git the folder is
    walked, skipping hidden folders, build output and compiled files. A file with a NUL byte is binary.
    """
    root = pathlib.Path(root)
    listing = subprocess.run(["git", "-C", str(root), "ls-files", "-z"], capture_output=True)
    if listing.returncode == 0:
        names = [name for name in listing.stdout.decode("utf-8", "surrogateescape").split("\0") if name]
    else:
        names = []
        for directory, folders, files in os.walk(root):
            folders[:] = [
                folder for folder in folders
                if not folder.startswith(".") and folder not in SKIPPED_FOLDERS
                and not folder.startswith("twister-out")
            ]
            for name in files:
                if not name.endswith(".pyc"):
                    names.append(str((pathlib.Path(directory) / name).relative_to(root)))
    found = []
    for name in sorted(names):
        path = root / name
        if not path.is_file():
            continue
        data = path.read_bytes()
        if b"\0" not in data and b"\r" in data:
            found.append(name)
    return found


def ztest_cases(source, options):
    """The ZTEST cases that a source file has in an image with these CONFIG_ options on."""
    total = 0
    active = []
    for line in source.splitlines():
        directive = re.match(r"#\s*(ifdef|ifndef|if|elif|else|endif)\b\s*(\w*)", line)
        if directive is None:
            if line.startswith("ZTEST("):
                if None in active:
                    raise AssertionError(f"cannot tell which configuration has {line}")
                total += all(active)
        elif directive[1] in ("ifdef", "ifndef"):
            known = directive[2].startswith("CONFIG_")
            active.append((directive[2] in options) == (directive[1] == "ifdef") if known else None)
        elif directive[1] == "if":
            active.append(None)
        elif directive[1] == "elif":
            active[-1] = None
        elif directive[1] == "else":
            active[-1] = None if active[-1] is None else not active[-1]
        else:
            active.pop()
    return total


def ztest_count(directory):
    """The ZTEST cases that Twister runs in a folder, added up over the folder's configurations.

    Where an argument CRUX_*_SCENARIO of testcase.yaml picks the source, each case is in one configuration.
    Elsewhere every configuration builds every source, with the options of prj.conf and its own.
    """
    directory = pathlib.Path(directory)
    if not (directory / "testcase.yaml").exists():
        return 0
    sources = [read(path) for path in sorted(directory.rglob("*.c"))]
    if re.search(r"\bCRUX_\w+_SCENARIO\b", read(directory / "testcase.yaml")):
        return sum(len(re.findall(r"^ZTEST\(", source, re.MULTILINE)) for source in sources)
    total = 0
    for test in yaml.safe_load(read(directory / "testcase.yaml"))["tests"].values():
        settings = read(directory / "prj.conf").splitlines()
        settings += (test or {}).get("extra_configs", []) + (test or {}).get("extra_args", [])
        values = dict(line.split("=", 1) for line in settings if line.startswith("CONFIG_"))
        options = {name for name, value in values.items() if value.strip() != "n"}
        total += sum(ztest_cases(source, options) for source in sources)
    return total


def testcase_ids(directory):
    ids = []
    for path in sorted(pathlib.Path(directory).rglob("testcase.yaml")):
        ids += list(yaml.safe_load(read(path))["tests"])
    return ids


def backticked_repository_paths(text):
    """Tokens in backticks that name a file or folder of this repository."""
    top = ("scripts/framework/", "docs/framework/", "tests/", ".devcontainer/", ".github/", "budgets/", "tests/framework/fixture/image/", "workload/",
           "scripts/framework/release/")
    roots = ("west.yml", "CONTRIBUTING.md", "README.md", "RELEASE.md", "CHANGELOG.md", ".clang-format",
             ".clang-tidy", ".gitignore")
    paths = set()
    for token in re.findall(r"`([^`\n]+)`", text):
        token = token.strip()
        if " " in token or any(mark in token for mark in "<>*$"):
            continue
        if token.startswith(top) or token in roots:
            paths.add(token.rstrip(","))
    return sorted(paths)


class Page(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = read(PAGE)
        cls.page = cls.text
        cls.dev = section(cls.text, "Dev Container")
        cls.quick = section(cls.text, "Set up the Dev Container")
        cls.tutorial = read(TUTORIAL)
        cls.native = read(NATIVE)


class NativePage(Page):
    """Checks of the how-to for the route without the Dev Container."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.text = cls.native


class Structure(Page):
    def test_the_set_up_steps_are_the_first_subsection_of_the_dev_container_section(self):
        found = headings(self.text)
        titles = [title for _, title, _ in found]
        container = titles.index("Dev Container")
        self.assertEqual("Set up the Dev Container", titles[container + 1])
        self.assertEqual(3, found[container + 1][0])

    def test_the_container_route_comes_before_the_native_route(self):
        titles = [title for _, title, _ in headings(self.text)]
        self.assertLess(titles.index("Prerequisites"), titles.index("Dev Container"))
        self.assertLess(titles.index("Dev Container"), titles.index("Without the Dev Container"))
        self.assertIn("What you need first", [title for _, title, _ in headings(self.native)])

    def test_the_page_is_environment_and_first_command_only(self):
        # Getting started stays short; the container details live on Crux's Getting started and the how-to.
        self.assertLessEqual(len(self.text.splitlines()), 100)
        self.assertLessEqual(len(section(self.text, "Without the Dev Container").splitlines()), 40)
        self.assertIn("If you use a board", [t for _, t, _ in headings(self.text)])
        board = section(self.text, "If you use a board")
        for word in ("J-Link", "board-bring-up.md", "Crux board page"):
            self.assertIn(word, board, word)

    def test_the_page_no_longer_says_that_everything_runs_on_ubuntu_24_04(self):
        self.assertNotIn("Everything below runs on", self.text)

    def test_the_opening_names_the_route_and_the_short_native_section_has_the_same_check(self):
        opening = self.text[:self.text.index("\n## ")]
        self.assertIn("The Dev Container is the route", opening)
        native = section(self.text, "Without the Dev Container")
        self.assertIn("native-setup.md", native)
        self.assertIn("Ubuntu 24.04", native)
        self.assertIn("West version: v1.5.0", native)
        self.assertIn("bootstrap: zephyr  ok", self.quick)

    def test_the_opening_says_what_a_macos_user_can_do_natively(self):
        opening = section(self.text, "Without the Dev Container")
        self.assertIn("macOS", opening)
        self.assertIn("tooling tests", opening)
        self.assertIn("boundary check", opening)
        self.assertIn("host tests", opening)

    def test_the_evidence_explanation_is_on_the_architecture_page_and_linked(self):
        # Getting started is an entry page; the explanation lives on the explanation page.
        titles = [title for _, title, _ in headings(self.text)]
        self.assertNotIn("CI as the reference", titles)
        native_titles = [title for _, title, _ in headings(self.native)]
        for earlier in ("Fetch the Mbed TLS modules", "Run the base image scenarios", "Run the host tests",
                        "Run the tooling tests and the boundary check", "If something fails"):
            self.assertIn(earlier, native_titles, earlier)
        self.assertIn("ci-as-the-reference", anchors(read(ROOT / "docs" / "framework" / "architecture.md")))
        self.assertIn("architecture.md#ci-as-the-reference", self.text)
        # The dated record of the local runs is not on this page (its history page is deleted; Git keeps it).
        self.assertNotIn("What has been checked", titles)

    def test_every_numbered_list_counts_up_by_one(self):
        for text in (self.page, self.native):
            self.check_numbered_lists(text)

    def check_numbered_lists(self, text):
        fenced = False
        previous = None
        for number, line in enumerate(text.splitlines(), 1):
            if line.lstrip().startswith("```"):
                fenced = not fenced
                continue
            if fenced:
                continue
            match = re.match(r"^(\d+)\. ", line)
            if match:
                value = int(match.group(1))
                if previous is not None:
                    self.assertEqual(previous + 1, value, f"line {number}: {line[:50]}")
                previous = value
            elif line.strip() and not line.startswith((" ", "\t")):
                previous = None

    def test_the_headings_that_other_files_link_to_still_exist(self):
        for anchor in ("dev-container", "set-up-the-dev-container"):
            self.assertIn(anchor, anchors(self.text))
        for anchor in ("what-you-need-first", "fetch-the-mbed-tls-modules", "run-the-base-image-scenarios"):
            self.assertIn(anchor, anchors(self.native))


class QuickStart(Page):
    def commands(self):
        return "\n".join(code_blocks(self.quick))

    def test_the_container_set_up_is_crux_s_and_the_page_does_not_repeat_it(self):
        # Docker, the clone, its folder layout and the first build of the container have one home.
        self.assertIn("(../getting-started.md)", self.quick)
        self.assertIn("(../getting-started.md#2-folder-layout)", self.quick)
        for gone in ("docker run --rm hello-world", "git clone", "dev-shell.sh"):
            self.assertNotIn(gone, self.text, gone)

    def test_the_ready_check_and_what_done_looks_like(self):
        self.assertIn("scripts/bootstrap.sh status", self.commands())
        # Crux's status prints "bootstrap: " and the step padded to seven characters, then its state.
        script = read(ROOT / "scripts" / "bootstrap.sh")
        self.assertIn("line=$(printf '%-7s %s' \"$name\" \"$result\")", script)
        self.assertIn("bootstrap: zephyr  ok", self.quick)

    @ci_map.needs_tomllib
    def test_the_one_shot_twister_command_is_the_one_that_ci_and_the_container_job_run(self):
        commands = "\n".join(code_blocks(self.tutorial))
        self.assertIn(ROOT_TWISTER, commands)
        self.assertNotIn("dev-shell.sh", commands)
        # The container job runs it from the workspace folder, like the base job.
        container_job = norm(ci_map.commands("framework-devcontainer"))
        self.assertIn("cd .. " + ONE_SHOT_TWISTER, container_job)
        self.assertEqual(ONE_SHOT_TWISTER, norm(ci_map.command("base-native-sim")))

    @ci_map.needs_tomllib
    def test_the_tooling_tests_run_as_the_container_job_runs_them(self):
        self.assertIn("python -m unittest discover -s tests/framework/tooling", "\n".join(code_blocks(self.tutorial)))
        self.assertIn("devcontainer-exec.sh python -m unittest discover -s tests/framework/tooling",
                      norm(ci_map.commands("framework-devcontainer")))

    def test_one_scenario_has_a_command_and_its_directory_exists(self):
        self.assertIn("`crux/tests/framework/base`", self.native)
        self.assertTrue((ROOT / "tests" / "framework" / "base" / "testcase.yaml").is_file())

    def test_the_quick_start_says_where_the_outputs_are(self):
        self.assertIn("twister-out", self.tutorial)
        self.assertIn("build/", self.tutorial)
        self.assertIn("/build/", read(ROOT / ".gitignore"))

    def test_every_script_named_in_a_command_of_the_page_exists(self):
        for block in code_blocks(self.text) + code_blocks(self.native) + code_blocks(self.tutorial):
            for token in re.findall(r"(?<![\w/.-])((?:scripts|\.devcontainer)/[\w*./-]+)", block):
                if "*" in token:
                    self.assertTrue(list(ROOT.glob(token)), token)
                else:
                    self.assertTrue((ROOT / token).exists(), token)


def harness_configurations(directory):
    """The Twister ids of a directory whose harness is console or pytest: Twister counts one case for each."""
    found = []
    for path in sorted(pathlib.Path(directory).rglob("testcase.yaml")):
        data = yaml.safe_load(read(path))
        common = (data.get("common") or {}).get("harness")
        for name, test in data["tests"].items():
            if (test or {}).get("harness", common) in ("console", "pytest"):
                found.append(name)
    return found


class Counts(NativePage):
    FRAMEWORK = ROOT / "tests" / "framework"
    # Folders of tests/framework that the one-shot Twister run of this page does not run: they moved
    # in beside the Twister scenarios when the framework joined the Crux repository. fixture holds
    # the scenarios' fixture application and the base image. The scenario update needs MCUboot, so it has
    # no testcase.yaml and scripts/framework/check-update-image.sh runs it. The starter image, with its
    # first test, is templates/product/app, outside tests/framework (ADR-0032 M2).
    NOT_TWISTER = ("host", "tooling", "template", "product_integration", "fixture", "update")
    TEMPLATE = ROOT / "templates" / "product" / "app"

    def scenario_folders(self):
        return [d for d in sorted(self.FRAMEWORK.iterdir()) if d.is_dir() and d.name not in self.NOT_TWISTER]

    def twister_ids(self):
        self.assertEqual(["crux.framework.product.start"], testcase_ids(self.TEMPLATE))
        return testcase_ids(self.FRAMEWORK)

    def test_a_folder_counts_the_cases_of_each_of_its_configurations(self):
        # Two images of one source, 6 and 7 cases: the option of the second replaces one case by two others.
        self.assertEqual(13, ztest_count(self.FRAMEWORK / "network_flood"))
        # The option is on in prj.conf, and one configuration turns it off: 2 cases each.
        self.assertEqual(4, ztest_count(self.FRAMEWORK / "storage_port"))
        # Each configuration builds its own test file, or its own part of one.
        self.assertEqual(7, ztest_count(self.FRAMEWORK / "identity_required"))
        self.assertEqual(10, ztest_count(self.FRAMEWORK / "persistent_volume"))

    def test_the_framework_directory_has_36_configurations_and_101_test_cases(self):
        # Twister counts each ZTEST case and one case for each console or pytest configuration.
        self.assertEqual(36, len(self.twister_ids()))
        folders = self.scenario_folders()
        self.assertEqual(36, sum(len(testcase_ids(d)) for d in folders))
        self.assertEqual(101, sum(ztest_count(d) + len(harness_configurations(d)) for d in folders))
        self.assertIn("36 of 36 executed test configurations passed", self.text)
        self.assertIn("101 of 101 executed test cases passed", self.text)
        for page in ("tutorial.md", "native-setup.md"):
            self.assertIn("All 36 Twister ids", read(ROOT / "docs" / "framework" / page), page)

    def test_the_page_lists_every_twister_id_of_the_framework_directory(self):
        for identifier in self.twister_ids():
            parts = identifier.split(".")
            self.assertIn(".".join(parts[:3]), self.text, identifier)
            if len(parts) > 3:
                self.assertIn(f".{parts[3]}", self.text, identifier)


class QuotedFailureLines(unittest.TestCase):
    """Each quoted failure line of Crux's bootstrap script is one that the script's printf can print."""

    QUOTES = (
        ("docs/framework/troubleshooting.md", "scripts/bootstrap.sh",
         "bootstrap: zephyr FAILED (exit N) after T. Log: /opt/crux-cache/bootstrap/zephyr.log. "
         "Rerun: scripts/bootstrap.sh zephyr. See docs/getting-started.md, section 6."),
    )

    @staticmethod
    def formats(script):
        # Every printf format of the script, as a pattern in which each %s stands for any text. Generic
        # formats such as 'setup: %s' are left out: they would match any line.
        found = re.findall(r"printf '([^']*)\\n'", (ROOT / script).read_text())
        return [re.compile(".+".join(re.escape(part) for part in fmt.split("%s")))
                for fmt in found if len(fmt.replace("%s", "")) >= 20]

    def test_each_quoted_line_is_on_its_page_and_matches_a_printf_of_its_script(self):
        for page, script, quote in self.QUOTES:
            self.assertIn(f"`{quote}`", (ROOT / page).read_text(), page)
            self.assertTrue(any(f.fullmatch(quote) for f in self.formats(script)), f"{page}: {quote}")


class Repository(Page):
    """Line ends and the hidden files that a copy can lose, for the framework's files."""

    # Paths of the framework, the files that this suite checked before it joined the Crux repository.
    FRAMEWORK_PATHS = ("framework/", "tests/framework/fixture/image/", "templates/product/app/",
                       "tests/framework/", "scripts/framework/", "docs/framework/", ".github/workflows/framework-")

    def test_no_file_of_the_framework_has_a_carriage_return(self):
        # A framework file needs no CR, so a CR in one is a line-end defect.
        found = [n for n in files_with_carriage_return(ROOT) if n.startswith(self.FRAMEWORK_PATHS)]
        self.assertEqual([], found)

    def test_the_crlf_fix_does_not_rewrite_the_files_of_the_repository(self):
        # Crux keeps recorded console logs with CR bytes as evidence, so stripping every CR would
        # change them. The fix is a fresh clone with the LF setting.
        row = next(line for line in read(ROOT / "docs/framework/troubleshooting.md").splitlines()
                   if line.startswith("| `env: bash\\r:"))
        self.assertNotIn("sed -i", row)
        self.assertNotIn("git add -A", row)
        self.assertIn("git clone -c core.autocrlf=false", row)

    @ci_map.needs_workflows
    def test_the_hidden_files_that_a_zip_can_lose_exist(self):
        for name in (".clang-format", ".clang-tidy", ".gitignore", ".gitattributes", ".devcontainer", ".github"):
            self.assertTrue((ROOT / name).exists(), name)

    def test_the_line_ends_are_pinned_by_gitattributes_and_the_page_says_a_clone_has_lf(self):
        self.assertIn("*.sh text eol=lf", read(ROOT / ".gitattributes"))
        self.assertIn(".gitattributes", read(TROUBLE))

    def test_the_page_does_not_call_a_changed_behaviour_planned(self):
        for page in (self.page, self.native, self.tutorial):
            self.assertNotIn("planned", page.lower())


class CarriageReturnScan(unittest.TestCase):
    def test_only_a_tracked_file_with_crlf_is_reported(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            subprocess.run(["git", "init", "-q", str(root)], check=True)
            (root / "lf.txt").write_bytes(b"one\ntwo\n")
            (root / "crlf.txt").write_bytes(b"one\r\ntwo\r\n")
            (root / "image.bin").write_bytes(b"\0\r\n\0")
            (root / "__pycache__").mkdir()
            (root / "__pycache__" / "x.cpython-312.pyc").write_bytes(b"\r\n")
            (root / "untracked.txt").write_bytes(b"a\r\n")
            subprocess.run(["git", "-C", str(root), "add", "lf.txt", "crlf.txt", "image.bin"], check=True)
            self.assertEqual(["crlf.txt"], files_with_carriage_return(root))

    def test_without_git_hidden_folders_build_output_and_compiled_files_are_skipped(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "lf.txt").write_bytes(b"one\n")
            (root / "crlf.txt").write_bytes(b"one\r\n")
            for folder in (".hidden", "build", "__pycache__", ".pytest_cache", "twister-out-workload", ".venv"):
                (root / folder).mkdir()
                (root / folder / "f.txt").write_bytes(b"\r\n")
            (root / "mod.pyc").write_bytes(b"\r\n")
            self.assertEqual(["crlf.txt"], files_with_carriage_return(root))


class Review(Page):
    """Statements that a review of the first version found false or unsafe."""

    def test_no_sentence_promises_a_dev_container_result_for_every_revision(self):
        for page in (self.page, self.native, self.tutorial):
            self.assertNotIn("for the revision that you are reading", page)
        # The workflow is called from Crux's ci.yml; the scope of its job in the map file is its path filter.
        paths = ci_map.data()["scopes"]["framework-devcontainer"]
        self.assertNotIn("docs/framework/**", paths)
        self.assertFalse([p for p in paths if p.startswith("docs/")], paths)

    def test_the_wsl_daemon_start_failure_row_is_there_and_labelled(self):
        row = next(line for line in read(TROUBLE).splitlines() if "iptables" in line)
        self.assertIn("general knowledge", row)
        self.assertIn("not tested", row)


class MarkdownLinks(unittest.TestCase):
    """Relative links and anchors of the files that this page set owns resolve."""

    FILES = (PAGE, NATIVE, TROUBLE, TUTORIAL)

    def test_the_relative_links_and_anchors_resolve(self):
        problems = []
        for path in self.FILES + (README,):
            text = read(path)
            body = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
            for target in re.findall(r"\[[^\]]*\]\(([^)\s]+)\)", body):
                if re.match(r"^(https?:|mailto:)", target):
                    continue
                file_part, _, fragment = target.partition("#")
                resolved = (path.parent / file_part).resolve() if file_part else path
                relative = resolved.relative_to(ROOT).as_posix() if ROOT in resolved.parents or resolved == ROOT else ""
                if relative in PLANNED_PAGES and not resolved.exists():
                    continue
                if not resolved.exists():
                    problems.append(f"{path.name}: {target}: no such file")
                    continue
                if fragment and resolved.suffix == ".md" and fragment not in anchors(read(resolved)):
                    problems.append(f"{path.name}: {target}: no such heading")
        self.assertEqual([], problems)


class Troubleshooting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = read(TROUBLE)

    def rows(self):
        rows = []
        for line in self.text.splitlines():
            if line.startswith("|") and not re.match(r"^\|[\s:|-]+\|$", line):
                # A pipe inside a cell is written \| and does not end the cell.
                rows.append([cell.strip() for cell in re.split(r"(?<!\\)\|", line.strip()[1:-1])])
        return rows

    def test_the_tables_have_five_columns_and_a_header(self):
        header = ["Symptom", "Where it appears", "Cause", "Fix", "More"]
        rows = self.rows()
        self.assertIn(header, rows)
        for row in rows:
            self.assertEqual(5, len(row), row)

    def test_there_are_enough_symptoms_and_none_is_empty(self):
        rows = [row for row in self.rows() if row[0] != "Symptom"]
        self.assertGreaterEqual(len(rows), 20)
        for row in rows:
            for cell in row:
                self.assertTrue(cell, row)

    @ci_map.needs_workflows
    def test_every_file_or_script_that_the_page_names_exists(self):
        paths = backticked_repository_paths(self.text)
        self.assertTrue(paths)
        for name in paths:
            self.assertTrue((ROOT / name).exists(), name)

    def test_every_message_that_the_page_quotes_is_in_the_file_that_prints_it(self):
        messages = {
            "scripts/check-format.sh": ("but clang-format", "is required", "cannot run"),
            "scripts/framework/check_boundary.py": ("run from the repository root or pass --repo",
                                          "boundary violation(s)", "no checked tree under",
                                          "not a public Crux header at the pinned revision"),
            "scripts/framework/analyze_host.py": ("cannot run cmake", "Not analysed",
                                        "is version", "cannot run"),
            "scripts/framework/check_spdx.py": ("needs the first line",),
            "scripts/framework/budgets/check.py": ("unknown build configuration, no limits are declared for it",
                                 "measured but no limit is declared",
                                 "a limit is declared but the region was not measured"),
            "scripts/ci/budget.sh": ("the capability was not built",),
            "scripts/bootstrap-zephyr.sh": ("Expected repo at",),
            "tests/framework/tooling/test_text_accuracy.py": ("does not name these scripts",),
        }
        for name, fragments in messages.items():
            source = read(ROOT / name)
            for fragment in fragments:
                self.assertIn(fragment, source, f"{name}: {fragment}")
                self.assertIn(fragment, self.text, f"troubleshooting.md: {fragment}")

    def test_the_format_check_version_is_the_one_of_the_script_and_the_tool_pins(self):
        required = re.search(r'required_version="([^"]+)"', read(ROOT / "scripts" / "check-format.sh")).group(1)
        self.assertEqual(required, re.search(r"^clang-format==(\S+)$", read(TOOLS), re.M).group(1))
        self.assertIn(f"clang-format {required}", self.text)
        self.assertIn(f"clang-format=={required}", self.text)

    def test_the_boundary_exit_codes_are_the_ones_of_the_script(self):
        source = read(ROOT / "scripts" / "framework" / "check_boundary.py")
        self.assertIn("return 2", source)
        self.assertIn("return 1", source)
        self.assertIn("exit status 2", self.text)

    def test_the_boundary_line_format_is_the_one_that_the_script_prints(self):
        self.assertIn('print(f"{v.path}:{v.line}: {v.include}: {v.reason}")',
                      read(ROOT / "scripts" / "framework" / "check_boundary.py"))
        self.assertIn("path:line: include: reason", self.text)

    @ci_map.needs_tomllib
    def test_the_strong_boundary_form_is_the_one_that_ci_runs(self):
        strong = "check_boundary.py --repo crux --crux-root crux"
        exact = re.escape(strong) + r"(?![-\w])"
        self.assertRegex(self.text, exact)
        self.assertRegex(norm(ci_map.run("boundary-check")), exact)

    def test_the_doc_pinned_tests_it_names_exist(self):
        for name in ("test_text_accuracy.py",):
            self.assertIn(name, self.text)
            self.assertTrue((ROOT / "tests" / "framework" / "tooling" / name).is_file(), name)

    def test_the_ci_log_section_points_at_the_job_table_and_does_not_copy_it(self):
        self.assertIn("contributing.md#build-and-test", self.text)
        self.assertNotIn("| Workflow | Jobs | When |", self.text)
        for job in ("Tooling tests", "Static analysis", "Boundary check"):
            self.assertIn(job, read(ROOT / "docs" / "framework" / "contributing.md"))

    @ci_map.needs_workflows
    def test_the_job_names_in_the_log_guide_are_jobs_of_the_workflows(self):
        guide = section(self.text, "How to read the CI logs")
        names = []
        for workflow in ("framework.yml",):
            names += [job["name"] for job in yaml.safe_load(read(WORKFLOWS / workflow))["jobs"].values()]
        quoted = ("Tooling tests", "Static analysis", "Patch style", "Boundary check", "West pins", "Budget",
                  "Dev container", "base build", "minimal build")
        for job in quoted:
            self.assertIn(f"`{job}`", guide)
            self.assertTrue(any(name.startswith(job) for name in names), job)

    def test_the_pep_668_and_enum_compare_rows_refer_to_the_pages_that_state_them(self):
        self.assertIn("PEP 668", self.text)
        self.assertIn("externally-managed-environment", self.text)
        self.assertIn("-Werror=enum-compare", self.text)
        self.assertIn("-Werror=enum-compare", read(ROOT / "docs" / "framework" / "adding-a-capability.md"))

    def test_the_text_has_no_private_planning_reference(self):
        self.assertIsNone(re.search(r"\b(?:OD|WD)[0-9]+\b|skeleton plan|work package", self.text, re.I))


class Readme(unittest.TestCase):
    def test_the_quick_start_section_points_at_the_tutorial_and_the_details(self):
        text = read(README)
        start = text.index("## Quick start")
        paragraph = text[start:text.index("\n## ", start + 1)]
        self.assertIn("](tutorial.md)", paragraph)
        self.assertIn("](getting-started.md#set-up-the-dev-container)", paragraph)
        self.assertIn("Dev Container", paragraph)
        self.assertNotIn("dev-shell.sh", paragraph)
        self.assertIn("](troubleshooting.md)", paragraph)
        self.assertLessEqual(len(paragraph.strip().splitlines()), 16)


if __name__ == "__main__":
    unittest.main()
