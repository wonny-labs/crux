# SPDX-License-Identifier: Apache-2.0
"""Check scripts/lib/zephyr-tree-modules.sh, which gives a separate Zephyr tree its own HAL modules.

The wolfSSL TLS socket runs build a patched copy of Zephyr v4.4.2 beside the workspace, whose HAL
modules follow the Zephyr that west.yml pins. A build on the copy needs the modules that the copy's
own west.yml pins. These cases run the library on small local Git repositories, with no network: a
workspace checkout at another revision, a shallow workspace that lacks the wanted commit, and an
upstream that serves the commit by its full SHA, as GitHub does.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
LIBRARY = REPO / "scripts/lib/zephyr-tree-modules.sh"


def git(*args, cwd=None):
    result = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True, check=True)
    return result.stdout.strip()


def library(function, *args):
    """Run one library function in a fresh shell, as a script that sourced it would."""
    command = f'source "$0"; {function} "$@"'
    return subprocess.run(["bash", "-c", command, str(LIBRARY), *map(str, args)],
                          capture_output=True, text=True)


def make_upstream(root, name):
    """An upstream repository with two commits; returns (path, first, second)."""
    path = root / "upstream" / name
    path.mkdir(parents=True)
    git("init", "-q", "-b", "main", str(path))
    git("config", "user.email", "test@example.invalid", cwd=path)
    git("config", "user.name", "test", cwd=path)
    # GitHub serves a reachable commit by its full SHA. A local upload-pack needs to be told to.
    git("config", "uploadpack.allowReachableSHA1InWant", "true", cwd=path)
    revisions = []
    for text in ("first", "second"):
        (path / "file.txt").write_text(f"{name} {text}\n")
        git("add", "file.txt", cwd=path)
        git("commit", "-q", "-m", text, cwd=path)
        revisions.append(git("rev-parse", "HEAD", cwd=path))
    return path, revisions[0], revisions[1]


def has_commit(repository, revision):
    return subprocess.run(["git", "cat-file", "-e", f"{revision}^{{commit}}"], cwd=repository,
                          capture_output=True).returncode == 0


def shallow_workspace_checkout(upstream, destination):
    """A depth-1 checkout of upstream's newest commit, as a Dev Container workspace has."""
    git("clone", "-q", "--depth", "1", upstream.as_uri(), str(destination))
    return destination


def west_yml(url_base, projects):
    lines = ["manifest:", "  defaults:", "    remote: upstream", "", "  remotes:",
             "    - name: upstream", f"      url-base: {url_base}", "    - name: other",
             "      url-base: https://example.invalid/other", "", "  projects:"]
    for name, fields in projects.items():
        lines.append(f"    - name: {name}")
        lines.extend(f"      {key}: {value}" for key, value in fields.items())
        lines.extend(["      groups:", "        - hal"])
    lines.extend(["", "  self:", "    path: zephyr"])
    return "\n".join(lines) + "\n"


class WestProjectTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.manifest = self.root / "west.yml"
        self.manifest.write_text(west_yml("https://example.invalid/base", {
            "cmsis_6": {"repo-path": "CMSIS_6", "revision": "a" * 40, "path": "modules/hal/cmsis_6"},
            "hal_nxp": {"revision": "b" * 40, "path": "modules/hal/nxp"},
            "other_remote": {"remote": "other", "revision": "c" * 40, "path": "modules/other"},
            "short": {"revision": "abc123", "path": "modules/short"},
        }))

    def tearDown(self):
        self.directory.cleanup()

    def test_a_project_with_a_repo_path_takes_it_on_the_default_remote(self):
        result = library("crux_west_project", self.manifest, "cmsis_6")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(f"https://example.invalid/base/CMSIS_6 {'a' * 40} modules/hal/cmsis_6",
                         result.stdout.strip())

    def test_a_project_without_a_repo_path_takes_its_name(self):
        result = library("crux_west_project", self.manifest, "hal_nxp")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(f"https://example.invalid/base/hal_nxp {'b' * 40} modules/hal/nxp",
                         result.stdout.strip())

    def test_a_project_on_another_remote_takes_that_remote(self):
        result = library("crux_west_project", self.manifest, "other_remote")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(f"https://example.invalid/other/other_remote {'c' * 40} modules/other",
                         result.stdout.strip())

    def test_a_missing_project_is_refused(self):
        result = library("crux_west_project", self.manifest, "cmsis")
        self.assertNotEqual(0, result.returncode)
        self.assertEqual("", result.stdout)

    def test_a_revision_that_is_not_a_full_sha_is_refused(self):
        result = library("crux_west_project", self.manifest, "short")
        self.assertNotEqual(0, result.returncode)
        self.assertEqual("", result.stdout)


class PinnedCheckoutTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.upstream, self.old, self.new = make_upstream(self.root, "hal")

    def tearDown(self):
        self.directory.cleanup()

    def test_the_workspace_checkout_is_used_when_it_is_clean_at_the_revision(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        result = library("crux_pinned_checkout", workspace, own, "https://example.invalid/none", self.new)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(str(workspace), result.stdout.strip())
        self.assertFalse(own.exists())

    def test_a_shallow_workspace_without_the_revision_gets_a_checkout_from_upstream(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.old)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(str(own), result.stdout.strip())
        self.assertEqual(self.old, git("rev-parse", "HEAD", cwd=own))
        self.assertEqual("hal first\n", (own / "file.txt").read_text())
        # The workspace is not edited: same commit, and the old one was not fetched into it.
        self.assertEqual(self.new, git("rev-parse", "HEAD", cwd=workspace))
        self.assertFalse(has_commit(workspace, self.old))

    def test_a_workspace_that_holds_the_revision_elsewhere_needs_no_upstream(self):
        workspace = self.root / "workspace/hal"
        git("clone", "-q", str(self.upstream), str(workspace))
        own = self.root / "out/hal"
        result = library("crux_pinned_checkout", workspace, own, "https://example.invalid/none", self.old)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(str(own), result.stdout.strip())
        self.assertEqual(self.old, git("rev-parse", "HEAD", cwd=own))
        self.assertEqual(self.new, git("rev-parse", "HEAD", cwd=workspace))

    def test_a_dirty_workspace_checkout_at_the_revision_is_not_used(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        (workspace / "file.txt").write_text("edited\n")
        own = self.root / "out/hal"
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.new)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(str(own), result.stdout.strip())
        self.assertEqual("hal second\n", (own / "file.txt").read_text())

    def test_a_workspace_checkout_whose_status_fails_is_not_used(self):
        """A failing git status is not a clean one. A corrupt index makes it fail while HEAD reads."""
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        (workspace / ".git/index").write_bytes(b"not an index")
        own = self.root / "out/hal"
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.new)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(str(own), result.stdout.strip())
        self.assertEqual("hal second\n", (own / "file.txt").read_text())

    def test_an_earlier_checkout_whose_status_fails_is_refused(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        self.assertEqual(0, library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(),
                                    self.old).returncode)
        (own / ".git/index").write_bytes(b"not an index")
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.old)
        self.assertNotEqual(0, result.returncode)
        self.assertEqual("", result.stdout)
        self.assertIn("Delete it", result.stderr)

    def test_an_earlier_checkout_is_reused(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        first = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.old)
        self.assertEqual(0, first.returncode, first.stderr)
        again = library("crux_pinned_checkout", workspace, own, "https://example.invalid/none", self.old)
        self.assertEqual(0, again.returncode, again.stderr)
        self.assertEqual(str(own), again.stdout.strip())

    def test_an_earlier_checkout_with_an_edit_is_refused(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        self.assertEqual(0, library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(),
                                    self.old).returncode)
        (own / "file.txt").write_text("edited\n")
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.old)
        self.assertNotEqual(0, result.returncode)
        self.assertEqual("", result.stdout)
        self.assertIn("Delete it", result.stderr)

    def test_an_earlier_checkout_at_another_revision_is_refused(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        self.assertEqual(0, library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(),
                                    self.old).returncode)
        git("-c", "user.email=test@example.invalid", "-c", "user.name=test", "commit", "-q",
            "--allow-empty", "-m", "moved", cwd=own)
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), self.old)
        self.assertNotEqual(0, result.returncode)
        self.assertEqual("", result.stdout)

    def test_a_revision_that_upstream_does_not_have_is_refused(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/hal")
        own = self.root / "out/hal"
        result = library("crux_pinned_checkout", workspace, own, self.upstream.as_uri(), "d" * 40)
        self.assertNotEqual(0, result.returncode)
        self.assertEqual("", result.stdout)


class FetchMissingTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.upstream, self.old, self.new = make_upstream(self.root, "zephyr")

    def tearDown(self):
        self.directory.cleanup()

    def test_a_copy_of_a_shallow_workspace_gets_the_old_revision_and_the_workspace_does_not(self):
        workspace = shallow_workspace_checkout(self.upstream, self.root / "workspace/zephyr")
        tree = self.root / "out/zephyr-wolf"
        git("clone", "-q", "--shared", "--no-checkout", str(workspace), str(tree))
        result = library("crux_git_fetch_missing", tree, self.upstream.as_uri(), self.old)
        self.assertEqual(0, result.returncode, result.stderr)
        git("checkout", "-q", "--detach", self.old, cwd=tree)
        self.assertEqual("zephyr first\n", (tree / "file.txt").read_text())
        self.assertFalse(has_commit(workspace, self.old))

    def test_a_revision_already_present_needs_no_upstream(self):
        tree = self.root / "out/zephyr-wolf"
        git("clone", "-q", str(self.upstream), str(tree))
        result = library("crux_git_fetch_missing", tree, "https://example.invalid/none", self.old)
        self.assertEqual(0, result.returncode, result.stderr)

    def test_a_revision_that_upstream_does_not_have_is_refused(self):
        tree = self.root / "out/zephyr-wolf"
        git("clone", "-q", str(self.upstream), str(tree))
        result = library("crux_git_fetch_missing", tree, self.upstream.as_uri(), "d" * 40)
        self.assertNotEqual(0, result.returncode)


class TreeHalModulesTest(unittest.TestCase):
    def test_the_list_follows_the_tree_and_keeps_the_workspace_where_it_matches(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            pins = {}
            workspace = root / "workspace"
            for name, path, repo_path in (("cmsis", "modules/hal/cmsis", None),
                                          ("cmsis_6", "modules/hal/cmsis_6", "CMSIS_6"),
                                          ("hal_nxp", "modules/hal/nxp", None)):
                upstream, old, new = make_upstream(root, repo_path or name)
                shallow_workspace_checkout(upstream, workspace / path)
                # The tree pins cmsis at the workspace's revision and the other two at older ones.
                fields = {"revision": new if name == "cmsis" else old, "path": path}
                if repo_path:
                    fields = {"repo-path": repo_path, **fields}
                pins[name] = fields
            tree = root / "zephyr-wolf"
            tree.mkdir()
            (tree / "west.yml").write_text(west_yml((root / "upstream").as_uri(), pins))
            folder = root / "out/modules"
            result = library("crux_tree_hal_modules", workspace, tree, folder)
            self.assertEqual(0, result.returncode, result.stderr)
            self.assertEqual(f"{workspace}/modules/hal/cmsis;{folder}/cmsis_6;{folder}/hal_nxp",
                             result.stdout.strip())
            self.assertEqual(pins["cmsis_6"]["revision"], git("rev-parse", "HEAD", cwd=folder / "cmsis_6"))
            self.assertEqual(pins["hal_nxp"]["revision"], git("rev-parse", "HEAD", cwd=folder / "hal_nxp"))

    def test_a_tree_whose_west_yml_lacks_a_module_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tree = root / "zephyr-wolf"
            tree.mkdir()
            (tree / "west.yml").write_text(west_yml("https://example.invalid/base", {
                "hal_nxp": {"revision": "a" * 40, "path": "modules/hal/nxp"}}))
            result = library("crux_tree_hal_modules", root / "workspace", tree, root / "out")
            self.assertNotEqual(0, result.returncode)
            self.assertEqual("", result.stdout)
            self.assertIn("names no full revision of cmsis.", result.stderr)
            self.assertFalse((root / "out").exists())


if __name__ == "__main__":
    unittest.main()
