# SPDX-License-Identifier: Apache-2.0
"""Checks for how `scripts/bootstrap-zephyr.sh` calls `west update` and reports its progress.

The script runs against a stub `west` and a stub Python in a temporary workspace. Projects that
"west fetched" are real Git repositories cloned from a local upstream repository, so the history
checks, the tag fetch and the full-history fetch run real Git, without the network. They prove
nothing about the real fetch from GitHub.
"""
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts" / "bootstrap-zephyr.sh"
GIT_ID = ["-c", "user.name=test", "-c", "user.email=test@example.invalid"]


def git(*arguments, cwd=None):
    return subprocess.run(["git", *arguments], cwd=cwd, check=True, capture_output=True, text=True).stdout.strip()


class BootstrapZephyrUpdateTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-zephyr-update-test-")
        self.root = Path(self.temporary.name).resolve()  # macOS: /var is a symlink to /private/var
        self.workspace = self.root / "workspace"
        self.repo = self.workspace / "crux"
        self.repo.mkdir(parents=True)
        subprocess.run(["git", "init", "-q", str(self.repo)], check=True)
        (self.workspace / ".west").mkdir()
        (self.workspace / ".west" / "config").write_text("")
        self.log = self.root / "west.log"
        # The output of `west list`; without the file, west cannot list yet (imports unresolved).
        self.west_list = self.root / "west-list"
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.stub(self.bin / "west", f"""
echo "west $*" >> "{self.log}"
case "$1" in
    topdir) echo "{self.workspace}" ;;
    list) [ -f "{self.west_list}" ] || exit 1; cat "{self.west_list}" ;;
    update)
        mkdir -p "{self.workspace}/zephyr/scripts"
        for name in requirements-base.txt requirements-build-test.txt requirements-run-test.txt; do
            : > "{self.workspace}/zephyr/scripts/$name"
        done
        [ -z "${{FAKE_UPDATE_SECONDS:-}}" ] || sleep "$FAKE_UPDATE_SECONDS"
        exit "${{FAKE_UPDATE_STATUS:-0}}" ;;
esac
exit 0
""")
        self.stub(self.bin / "python3", 'exit 0\n')

    def tearDown(self):
        self.temporary.cleanup()

    @staticmethod
    def stub(path, body):
        path.write_text("#!/bin/sh\n" + body)
        path.chmod(path.stat().st_mode | stat.S_IXUSR)

    def run_script(self, *arguments, **environment):
        env = {
            "PATH": f"{self.bin}:/usr/bin:/bin",
            "HOME": self.temporary.name,
            "CRUX_WORKSPACE": str(self.workspace),
            "CRUX_CACHE_DIR": str(self.root / "cache"),
            "CRUX_PYTHON": str(self.bin / "python3"),
            **environment,
        }
        return subprocess.run(["bash", str(SCRIPT), *arguments], cwd=self.repo, env=env,
                              capture_output=True, text=True, check=False)

    def update_call(self):
        calls = [line for line in self.log.read_text().splitlines() if line.startswith("west update")]
        self.assertEqual(len(calls), 1, calls)
        return calls[0]

    def assertOk(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    # A local upstream with two commits; the second one carries the release tag v9.9.9.
    def upstream(self, name="zephyr", tag="v9.9.9"):
        path = self.root / "upstream" / name
        git("init", "-q", str(path))
        git(*GIT_ID, "commit", "-q", "--allow-empty", "-m", "one", cwd=path)
        git(*GIT_ID, "commit", "-q", "--allow-empty", "-m", "two", cwd=path)
        if tag:
            git(*GIT_ID, "tag", "-a", tag, "-m", "release", cwd=path)
        return path, git("rev-parse", "HEAD", cwd=path)

    def fetched(self, relative, shallow, name=None, tag="v9.9.9"):
        """Make a project checkout as west would leave it, shallow or complete, and list it."""
        name = name or Path(relative).name
        upstream, pin = self.upstream(name, tag)
        path = self.workspace / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        depth = ["--depth=1"] if shallow else []
        git("clone", "-q", "--no-tags", *depth, f"file://{upstream}", str(path))
        with self.west_list.open("a") as listing:
            listing.write(f"{name} {path} {upstream} {pin}\n")
        return path

    def shallow(self, path):
        return git("rev-parse", "--is-shallow-repository", cwd=path) == "true"

    def test_update_fetches_only_the_pinned_revisions(self):
        result = self.run_script()
        self.assertOk(result)
        self.assertIn("--narrow", self.update_call().split())

    def test_update_shows_git_progress_outside_ci(self):
        # Git prints no progress when its output is not a terminal, so the fetch looks stuck.
        result = self.run_script()
        self.assertOk(result)
        self.assertIn("-o=--progress", self.update_call().split())

    def test_update_keeps_ci_logs_free_of_progress_lines(self):
        result = self.run_script(CI="true")
        self.assertOk(result)
        call = self.update_call().split()
        self.assertIn("--narrow", call)
        self.assertNotIn("-o=--progress", call)

    def test_a_new_workspace_fetches_only_the_last_commit(self):
        # Before the first update west cannot list the projects: nothing has been fetched yet.
        result = self.run_script()
        self.assertOk(result)
        self.assertIn("-o=--depth=1", self.update_call().split())

    def test_a_workspace_of_shallow_checkouts_stays_shallow(self):
        self.fetched("zephyr", shallow=True)
        self.fetched("modules/hal/nxp", shallow=True, name="hal_nxp")
        self.assertOk(self.run_script())
        self.assertIn("-o=--depth=1", self.update_call().split())

    def test_a_checkout_with_full_history_is_never_made_shallow(self):
        # git fetch --depth=1 into a complete clone would make it shallow.
        self.fetched("zephyr", shallow=True)
        self.fetched("modules/hal/nxp", shallow=False, name="hal_nxp")
        self.assertOk(self.run_script())
        self.assertNotIn("-o=--depth=1", self.update_call().split())

    def test_a_complete_zephyr_counts_even_before_west_can_list_the_projects(self):
        self.fetched("zephyr", shallow=False)
        self.west_list.unlink()
        self.assertOk(self.run_script())
        self.assertNotIn("-o=--depth=1", self.update_call().split())

    def test_the_release_tag_of_the_pin_is_fetched_so_git_describe_gives_the_version(self):
        zephyr = self.fetched("zephyr", shallow=True)
        self.assertEqual(git("tag", cwd=zephyr), "")
        result = self.run_script()
        self.assertOk(result)
        self.assertEqual(git("describe", "--abbrev=12", "--always", cwd=zephyr), "v9.9.9")
        self.assertTrue(self.shallow(zephyr), "fetching the tag must not deepen the clone")
        self.assertIn("v9.9.9", result.stdout)

    def test_a_pin_without_a_tag_only_gets_a_note(self):
        zephyr = self.fetched("zephyr", shallow=True, tag=None)
        result = self.run_script()
        self.assertOk(result)
        self.assertEqual(git("tag", cwd=zephyr), "")
        self.assertIn("git describe", result.stdout + result.stderr)

    def test_an_unreachable_tag_source_warns_and_the_phase_still_succeeds(self):
        # The tag only makes git describe give the version; the workspace works without it.
        zephyr = self.fetched("zephyr", shallow=True)
        listing = self.west_list.read_text().split()
        listing[2] = str(self.root / "upstream" / "missing")
        self.west_list.write_text(" ".join(listing) + "\n")
        result = self.run_script()
        self.assertOk(result)
        self.assertEqual(git("tag", cwd=zephyr), "")
        self.assertIn("warning: could not read the tags of", result.stderr)
        self.assertRegex(result.stdout, r"zephyr \[1/2\] ok \(\d+s\)")

    def test_a_heartbeat_below_one_second_is_refused(self):
        for value in ("0", "-1", "abc", "0.5"):
            with self.subTest(value=value):
                result = self.run_script(CRUX_BOOTSTRAP_HEARTBEAT=value)
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn("CRUX_BOOTSTRAP_HEARTBEAT", result.stderr)
                self.assertFalse(self.log.exists() and "west update" in self.log.read_text())

    def test_full_history_on_request(self):
        zephyr = self.fetched("zephyr", shallow=True)
        nxp = self.fetched("modules/hal/nxp", shallow=True, name="hal_nxp")
        result = self.run_script(CRUX_WEST_FULL_HISTORY="1")
        self.assertOk(result)
        self.assertNotIn("-o=--depth=1", self.update_call().split())
        self.assertFalse(self.shallow(zephyr), result.stdout + result.stderr)
        self.assertFalse(self.shallow(nxp), result.stdout + result.stderr)
        self.assertEqual(git("rev-list", "--count", "HEAD", cwd=nxp), "2")

    def test_phases_are_numbered_with_their_source_time_and_result(self):
        result = self.run_script("--install-sdk")
        self.assertOk(result)
        headers = re.findall(r"^== zephyr \[(\d)/(\d)\] (.*)$", result.stdout, re.M)
        self.assertEqual([(n, total) for n, total, _ in headers], [("1", "3"), ("2", "3"), ("3", "3")])
        self.assertIn("github.com", headers[0][2])
        self.assertIn("PyPI", headers[1][2])
        self.assertIn("GitHub", headers[2][2])
        for number in "123":
            self.assertRegex(result.stdout, rf"zephyr \[{number}/3\] ok \(\d+s\)")

    def test_without_the_sdk_there_are_two_phases(self):
        result = self.run_script()
        self.assertOk(result)
        self.assertRegex(result.stdout, r"== zephyr \[2/2\] ")
        self.assertNotIn("[3/", result.stdout)

    def test_a_failed_phase_says_failed_and_keeps_the_exit_status(self):
        result = self.run_script(FAKE_UPDATE_STATUS="5")
        self.assertEqual(result.returncode, 5, result.stdout + result.stderr)
        self.assertRegex(result.stdout + result.stderr, r"zephyr \[1/2\] FAILED \(exit 5, \d+s\)")

    def test_a_long_phase_prints_a_heartbeat_with_the_folder_size(self):
        result = self.run_script(FAKE_UPDATE_SECONDS="3", CRUX_BOOTSTRAP_HEARTBEAT="1")
        self.assertOk(result)
        beats = [line for line in result.stdout.splitlines() if "still running" in line]
        self.assertTrue(beats, result.stdout)
        self.assertRegex(beats[0], r"^zephyr \[1/2\] still running: \d+s, .*\d+ [KMG]B")

    # The shared cache of the west projects (docs/getting-started.md#seed-a-new-workspace).

    def cache_run(self, **environment):
        result = self.run_script(CRUX_WEST_CACHE=str(self.root / "west-cache"), **environment)
        self.assertOk(result)
        return result

    def test_without_a_cache_setting_the_update_uses_no_cache(self):
        self.assertOk(self.run_script())
        self.assertNotIn("--path-cache", self.update_call())

    def test_the_update_clones_new_projects_from_the_shared_cache(self):
        self.cache_run()
        call = self.update_call().split()
        self.assertIn("--path-cache", call)
        self.assertEqual(str(self.root / "west-cache"), call[call.index("--path-cache") + 1])

    def test_the_update_stores_each_pin_and_its_release_tag_in_the_cache(self):
        self.fetched("zephyr", shallow=True)
        self.fetched("modules/hal/nxp", shallow=True, name="hal_nxp", tag=None)
        pins = {name: pin for name, _, _, pin in (line.split() for line in self.west_list.read_text().splitlines())}
        self.cache_run()
        for relative, name in [("zephyr", "zephyr"), ("modules/hal/nxp", "hal_nxp")]:
            with self.subTest(project=name):
                cached = self.root / "west-cache" / relative
                self.assertEqual(git("rev-parse", "--is-bare-repository", cwd=cached), "true")
                self.assertEqual(git("rev-parse", "refs/heads/manifest-rev", cwd=cached), pins[name])
                self.assertEqual(git("symbolic-ref", "HEAD", cwd=cached), "refs/heads/manifest-rev")
                self.assertTrue(self.shallow(cached))
                self.assertEqual(git("config", "--get", "crux.westCache", cwd=cached), "true")
        self.assertEqual(git("tag", cwd=self.root / "west-cache" / "zephyr"), "v9.9.9")

    def test_a_clone_from_the_cache_has_the_pin_and_tag_without_the_upstream(self):
        # The clone that west 1.5.0 makes from a path cache (init_project in west/app/project.py).
        self.fetched("zephyr", shallow=True)
        pin = self.west_list.read_text().split()[3]
        self.cache_run()
        subprocess.run(["rm", "-rf", str(self.root / "upstream")], check=True)
        clone = self.root / "second" / "zephyr"
        git("clone", "-q", "--origin", "origin", str(self.root / "west-cache" / "zephyr"), str(clone))
        self.assertEqual(git("cat-file", "-t", pin, cwd=clone), "commit")
        self.assertEqual(git("describe", "--abbrev=12", "--always", pin, cwd=clone), "v9.9.9")

    def test_an_unchanged_pin_leaves_the_cache_entry_alone(self):
        self.fetched("zephyr", shallow=True)
        self.cache_run()
        marker = self.root / "west-cache" / "zephyr" / "marker"
        marker.write_text("kept\n")
        self.cache_run()
        self.assertTrue(marker.exists())

    def test_a_moved_pin_replaces_the_cache_entry(self):
        zephyr = self.fetched("zephyr", shallow=True)
        old = self.west_list.read_text().split()[3]
        self.cache_run()
        upstream = self.root / "upstream" / "zephyr"
        git(*GIT_ID, "commit", "-q", "--allow-empty", "-m", "three", cwd=upstream)
        new = git("rev-parse", "HEAD", cwd=upstream)
        git("fetch", "-q", "--depth=1", "origin", cwd=zephyr)
        git("checkout", "-q", "--detach", new, cwd=zephyr)
        self.west_list.write_text(self.west_list.read_text().replace(old, new))
        self.cache_run()
        cached = self.root / "west-cache" / "zephyr"
        self.assertEqual(git("rev-parse", "refs/heads/manifest-rev", cwd=cached), new)
        missing = subprocess.run(["git", "cat-file", "-e", old], cwd=cached, capture_output=True)
        self.assertNotEqual(missing.returncode, 0, "the old pin must leave the cache")
        self.assertEqual([], [path.name for path in cached.parent.iterdir() if path.name != "zephyr"])

    def test_a_cache_that_cannot_be_written_only_warns(self):
        self.fetched("zephyr", shallow=True)
        blocker = self.root / "not-a-folder"
        blocker.write_text("")
        result = self.run_script(CRUX_WEST_CACHE=str(blocker / "west-cache"))
        self.assertOk(result)
        self.assertIn("warning: could not store", result.stderr)
        self.assertRegex(result.stdout, r"zephyr \[1/2\] ok \(\d+s\)")

    def test_a_checkout_at_an_entry_path_is_never_replaced(self):
        # CRUX_WEST_CACHE naming a real workspace must not delete its checkout and its changes.
        self.fetched("zephyr", shallow=True)
        other = self.root / "west-cache" / "zephyr"
        git("init", "-q", str(other))
        git(*GIT_ID, "commit", "-q", "--allow-empty", "-m", "someone's work", cwd=other)
        (other / "uncommitted.c").write_text("work\n")
        result = self.cache_run()
        self.assertTrue((other / "uncommitted.c").exists())
        self.assertEqual(git("log", "--format=%s", cwd=other), "someone's work")
        self.assertIn("warning: could not store zephyr", result.stderr)

    def test_a_bare_repository_that_the_script_did_not_make_is_kept(self):
        self.fetched("zephyr", shallow=True)
        other = self.root / "west-cache" / "zephyr"
        git("init", "-q", "--bare", str(other))
        result = self.cache_run()
        self.assertEqual(git("config", "--get", "core.bare", cwd=other), "true")
        self.assertNotEqual(subprocess.run(["git", "--git-dir", str(other), "config", "--get", "crux.westCache"],
                                           capture_output=True).returncode, 0)
        self.assertIn("warning: could not store zephyr", result.stderr)

    def test_a_relative_cache_path_is_refused_with_a_warning(self):
        self.fetched("zephyr", shallow=True)
        result = self.run_script(CRUX_WEST_CACHE="west-cache")
        self.assertOk(result)
        self.assertNotIn("--path-cache", self.update_call())
        self.assertIn("CRUX_WEST_CACHE must be an absolute path", result.stderr)
        self.assertFalse((self.repo / "west-cache").exists())

    def test_the_dev_container_keeps_the_cache_in_the_shared_volume(self):
        config = json.loads((REPO / ".devcontainer" / "devcontainer.json").read_text())
        self.assertIn("source=crux-host-cache,target=/opt/crux-cache,type=volume", config["mounts"])
        # A developer setting with the volume folder as its default: the cache serves the workspaces
        # of one computer, so scripts/ci/devcontainer-exec.sh, which copies only the fixed values,
        # leaves it off in CI.
        self.assertEqual("${localEnv:CRUX_WEST_CACHE:/opt/crux-cache/west-cache}",
                         config["containerEnv"]["CRUX_WEST_CACHE"])

    def move_repo(self, name):
        self.repo = self.repo.rename(self.workspace / name)

    def test_the_folder_crux_gives_no_deprecation_note(self):
        result = self.run_script()
        self.assertOk(result)
        self.assertNotIn("deprecated", result.stderr)

    def test_the_deprecated_folder_name_crux_pilot_is_still_accepted_and_says_so(self):
        # Clones made before the rename sit in a folder named crux-pilot.
        self.move_repo("crux-pilot")
        result = self.run_script()
        self.assertOk(result)
        self.update_call()
        self.assertIn("crux-pilot is deprecated", result.stderr)
        self.assertIn("docs/getting-started.md#", result.stderr)

    def test_another_folder_name_is_refused_before_west_runs(self):
        self.move_repo("crux-main")
        result = self.run_script()
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn(f"Expected repo at {self.workspace}/crux;", result.stderr)
        self.assertFalse(self.log.exists())


WEST = shutil.which("west")


@unittest.skipUnless(WEST, "west is required for the shared cache test with real west")
class SharedWestCacheTest(unittest.TestCase):
    """Two workspaces on one computer with real west: the second one fetches nothing.

    The projects come from a local upstream, which is removed before the second workspace is set
    up, so a fetch from the remote would fail.
    """

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-west-cache-test-")
        self.root = Path(self.temporary.name).resolve()
        self.upstream = self.root / "upstream" / "zephyr"
        git("init", "-q", str(self.upstream))
        git(*GIT_ID, "commit", "-q", "--allow-empty", "-m", "one", cwd=self.upstream)
        git(*GIT_ID, "commit", "-q", "--allow-empty", "-m", "two", cwd=self.upstream)
        git(*GIT_ID, "tag", "-a", "v9.9.9", "-m", "release", cwd=self.upstream)
        self.pin = git("rev-parse", "HEAD", cwd=self.upstream)
        self.bin = self.root / "bin"
        self.bin.mkdir()
        python = self.bin / "python3"
        python.write_text("#!/bin/sh\nexit 0\n")
        python.chmod(python.stat().st_mode | stat.S_IXUSR)

    def tearDown(self):
        self.temporary.cleanup()

    def workspace(self, name):
        repo = self.root / name / "crux"
        repo.mkdir(parents=True)
        (repo / "west.yml").write_text(
            "manifest:\n  projects:\n    - name: zephyr\n"
            f"      url: file://{self.upstream}\n      revision: {self.pin}\n"
            "  self:\n    path: crux\n")
        git("init", "-q", str(repo))
        git("add", "west.yml", cwd=repo)
        git(*GIT_ID, "commit", "-q", "-m", "manifest", cwd=repo)
        return repo

    def bootstrap(self, repo, **environment):
        env = {
            "PATH": f"{self.bin}:{Path(WEST).parent}:/usr/bin:/bin",
            "HOME": str(self.root),
            "CI": "true",
            "CRUX_WORKSPACE": str(repo.parent),
            "CRUX_CACHE_DIR": str(self.root / "cache"),
            "CRUX_PYTHON": str(self.bin / "python3"),
            "WEST_CONFIG_GLOBAL": str(self.root / "westconfig"),
            **environment,
        }
        return subprocess.run(["bash", str(SCRIPT)], cwd=repo, env=env, capture_output=True, text=True,
                               check=False)

    def test_a_second_workspace_clones_from_the_cache_without_the_remote(self):
        cache = str(self.root / "west-cache")
        first = self.bootstrap(self.workspace("first"), CRUX_WEST_CACHE=cache)
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        subprocess.run(["mv", str(self.upstream), str(self.upstream) + ".gone"], check=True)
        second_repo = self.workspace("second")
        second = self.bootstrap(second_repo, CRUX_WEST_CACHE=cache)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        zephyr = second_repo.parent / "zephyr"
        self.assertEqual(git("rev-parse", "HEAD", cwd=zephyr), self.pin)
        self.assertEqual(git("describe", "--abbrev=12", "--always", cwd=zephyr), "v9.9.9")
        self.assertEqual(git("rev-parse", "--is-shallow-repository", cwd=zephyr), "true")
        self.assertEqual(git("remote", "get-url", "origin", cwd=zephyr), f"file://{self.upstream}")

    def test_without_the_cache_the_second_workspace_needs_the_remote(self):
        first = self.bootstrap(self.workspace("first"))
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        subprocess.run(["mv", str(self.upstream), str(self.upstream) + ".gone"], check=True)
        second = self.bootstrap(self.workspace("second"))
        self.assertNotEqual(second.returncode, 0, second.stdout + second.stderr)


if __name__ == "__main__":
    unittest.main()
