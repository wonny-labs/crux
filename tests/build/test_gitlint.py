# SPDX-License-Identifier: Apache-2.0
"""Checks for the commit message rules: .gitlint and the scripts in scripts/gitlint/.

check-commits.sh runs gitlint on the commits of a branch; check-pr-title.sh applies the same rules
to a pull request title. Each test runs a copy of the scripts and .gitlint in a temporary
repository. The tests that need gitlint skip when the pinned version is not installed; set GITLINT
to name another executable.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
FIXTURES = Path(__file__).resolve().parent / "fixtures" / "gitlint"
SCRIPTS = REPO / "scripts" / "gitlint"
CONFIG = REPO / ".gitlint"
GITLINT = os.environ.get("GITLINT") or shutil.which("gitlint")
CO_AUTHOR = "Co-Authored-By: Example Author <author@example.com>"


def pinned_version():
    """The gitlint-core version that scripts/bootstrap.sh installs."""
    line = re.search(r'^tool_pins="([^"]+)"$', (REPO / "scripts" / "bootstrap.sh").read_text(), re.M)
    match = re.search(r"\bgitlint-core==(\S+)", line.group(1)) if line else None
    return match.group(1) if match else None


def installed_version():
    if not GITLINT:
        return None
    result = subprocess.run([GITLINT, "--version"], capture_output=True, text=True, check=False)
    match = re.search(r"version (\S+)", result.stdout)
    return match.group(1) if match else None


def needs_gitlint(test):
    version = installed_version()
    return unittest.skipUnless(version and version == pinned_version(),
                               f"gitlint {pinned_version()} is not installed (found {version})")(test)


def fixture(name):
    lines = (FIXTURES / name).read_text(encoding="utf-8").splitlines()
    return [line for line in lines if line and not line.startswith("#")]


class Repository:
    """A temporary Git repository with a copy of .gitlint and scripts/gitlint/."""

    def __init__(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-gitlint-test-")
        self.path = Path(self.temporary.name) / "crux"
        (self.path / "scripts").mkdir(parents=True)
        shutil.copytree(SCRIPTS, self.path / "scripts" / "gitlint")
        shutil.copy2(CONFIG, self.path / ".gitlint")
        self.env = dict(os.environ, GIT_AUTHOR_NAME="Test", GIT_AUTHOR_EMAIL="test@example.com",
                        GIT_COMMITTER_NAME="Test", GIT_COMMITTER_EMAIL="test@example.com",
                        GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
        if GITLINT:
            self.env["GITLINT"] = GITLINT
        self.git("init", "-q", "-b", "main")
        self.git("add", ".")
        self.commit("chore: add the commit message rules")
        self.git("update-ref", "refs/remotes/origin/main", "HEAD")

    def close(self):
        self.temporary.cleanup()

    def git(self, *arguments):
        return subprocess.run(["git", "-C", str(self.path), *arguments], env=self.env, check=True,
                              capture_output=True, text=True).stdout.strip()

    def commit(self, message):
        self.git("commit", "-q", "--allow-empty", "--no-verify", "-m", message)
        return self.git("rev-parse", "HEAD")

    def run(self, script, *arguments, env=None, stdin=""):
        # gitlint lints a message piped to its standard input instead of the commits, unless told
        # not to; a test runner or CI job may pipe one, so every run gets one.
        return subprocess.run(["bash", str(self.path / "scripts" / "gitlint" / script), *arguments],
                              cwd=self.path, env=env or self.env, capture_output=True, text=True,
                              input=stdin, check=False)


class GitlintTest(unittest.TestCase):
    def setUp(self):
        self.repo = Repository()
        self.addCleanup(self.repo.close)

    def assertPasses(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def assertFails(self, result, rule):
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"{rule} ", result.stdout + result.stderr)


class PullRequestTitleTest(GitlintTest):
    @needs_gitlint
    def test_good_titles_pass(self):
        for title in fixture("titles-good.txt"):
            with self.subTest(title=title):
                self.assertPasses(self.repo.run("check-pr-title.sh", title))

    @needs_gitlint
    def test_bad_titles_fail_with_the_expected_rule(self):
        for line in fixture("titles-bad.txt"):
            rule, title = line.split(" ", 1)
            with self.subTest(title=title):
                self.assertFails(self.repo.run("check-pr-title.sh", title), rule)

    @needs_gitlint
    def test_a_title_of_71_characters_passes_and_72_fails(self):
        title = "docs: clarify " + "x" * 57
        self.assertEqual(len(title), 71)
        self.assertPasses(self.repo.run("check-pr-title.sh", title))
        self.assertFails(self.repo.run("check-pr-title.sh", title + "x"), "T1")

    @needs_gitlint
    def test_an_empty_or_multi_line_title_fails(self):
        for title in ("", "docs: clarify component ownership\n\nsecond paragraph"):
            with self.subTest(title=title):
                result = self.repo.run("check-pr-title.sh", title)
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn("one line", result.stderr)

    def test_the_title_is_one_argument(self):
        for arguments in ((), ("docs: a", "docs: b")):
            with self.subTest(arguments=arguments):
                self.assertEqual(self.repo.run("check-pr-title.sh", *arguments).returncode, 2)


class CommitsTest(GitlintTest):
    @needs_gitlint
    def test_good_commits_on_the_branch_pass(self):
        self.repo.commit(f"feat(serial)!: change the queue creation contract\n\n"
                         f"BREAKING CHANGE: Consumers must use the revised queue options.\n\n{CO_AUTHOR}")
        self.repo.commit("docs: clarify component ownership")
        result = self.repo.run("check-commits.sh")
        self.assertPasses(result)
        self.assertIn("2 commits", result.stdout)

    @needs_gitlint
    def test_a_bad_commit_fails_and_is_named(self):
        self.repo.commit("docs: clarify component ownership")
        bad = self.repo.commit("Update the docs")
        result = self.repo.run("check-commits.sh", stdin="docs: a good message on standard input\n")
        self.assertFails(result, "CT1")
        self.assertIn(bad[:10], result.stdout + result.stderr)

    @needs_gitlint
    def test_an_empty_range_passes(self):
        result = self.repo.run("check-commits.sh")
        self.assertPasses(result)
        self.assertIn("0 commits", result.stdout)

    @needs_gitlint
    def test_commits_before_the_range_are_not_checked(self):
        self.repo.commit("Update the docs")
        self.repo.git("update-ref", "refs/remotes/origin/main", "HEAD")
        self.repo.commit("docs: clarify component ownership")
        self.assertPasses(self.repo.run("check-commits.sh"))

    @needs_gitlint
    def test_a_range_argument_replaces_the_default(self):
        base = self.repo.git("rev-parse", "HEAD")
        self.repo.commit("Update the docs")
        head = self.repo.commit("docs: clarify component ownership")
        self.assertPasses(self.repo.run("check-commits.sh", f"{head}~1..{head}"))
        self.assertFails(self.repo.run("check-commits.sh", f"{base}..{head}"), "CT1")

    @needs_gitlint
    def test_merge_revert_fixup_amend_and_squash_commits_are_skipped(self):
        start = self.repo.git("rev-parse", "HEAD")
        self.repo.git("switch", "-q", "-c", "side")
        self.repo.commit("test(thread): cover early wake-up handling")
        self.repo.git("switch", "-q", "main")
        self.repo.commit("docs: clarify component ownership")
        self.repo.git("merge", "-q", "--no-ff", "--no-edit", "side")
        self.assertEqual(len(self.repo.git("rev-list", "--parents", "-n", "1", "HEAD").split()), 3)
        self.repo.commit('Revert "docs: clarify component ownership"\n\nThis reverts an earlier commit.')
        self.repo.commit("fixup! docs: clarify component ownership")
        self.repo.commit("amend! docs: clarify component ownership\n\ndocs: clarify the ownership of components")
        self.repo.commit("squash! docs: clarify component ownership")
        result = self.repo.run("check-commits.sh", f"{start}..HEAD")
        self.assertPasses(result)

    @needs_gitlint
    def test_trailers_commit_ids_dates_and_long_body_lines_are_allowed(self):
        # CONTRIBUTING.md sets no wrap width for the body, and records keep commit IDs and dates.
        self.repo.commit("fix(file): reject impossible transfer counts\n\n"
                         "Reject a native provider count greater than the requested length before exposing "
                         "it as a successful transfer, as found on 2026-12-20 in "
                         f"{'0123456789abcdef' * 2}01234567.\n\n{CO_AUTHOR}")
        self.assertPasses(self.repo.run("check-commits.sh"))

    @needs_gitlint
    def test_a_body_needs_a_blank_line_after_the_title(self):
        self.repo.commit("docs: clarify component ownership\nno blank line before this body text")
        self.assertFails(self.repo.run("check-commits.sh"), "B4")


class MissingGitlintTest(GitlintTest):
    def test_scripts_stop_when_gitlint_cannot_run(self):
        env = dict(self.repo.env, GITLINT=str(self.repo.path / "no-such-gitlint"))
        for script, arguments in (("check-commits.sh", ()), ("check-pr-title.sh", ("docs: a title",))):
            with self.subTest(script=script):
                result = self.repo.run(script, *arguments, env=env)
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn(f"gitlint-core=={pinned_version()}", result.stderr)

    def test_scripts_stop_on_another_gitlint_version(self):
        stub = self.repo.path / "old-gitlint"
        stub.write_text("#!/bin/sh\necho 'gitlint, version 0.18.0'\n")
        stub.chmod(0o755)
        env = dict(self.repo.env, GITLINT=str(stub))
        result = self.repo.run("check-commits.sh", env=env)
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn("0.18.0", result.stderr)


class PinTest(unittest.TestCase):
    def test_the_scripts_require_the_version_that_bootstrap_installs(self):
        self.assertIsNotNone(pinned_version())
        text = (SCRIPTS / "lib.sh").read_text()
        self.assertIn(f'required_version="{pinned_version()}"', text)


if __name__ == "__main__":
    unittest.main()
