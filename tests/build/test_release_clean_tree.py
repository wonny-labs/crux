# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/check-release-clean-tree.py, the clean-tree check before a release build.

Each test builds temporary Git repositories, so Git must be installed. West is not needed: the
tests that read a west workspace put a small stand-in `west` on PATH that prints a fixed
`west list` output.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-release-clean-tree.py"
GIT = shutil.which("git")
MODULE_VARIABLES = ("ZEPHYR_MODULES", "ZEPHYR_EXTRA_MODULES", "EXTRA_ZEPHYR_MODULES")


def clean_environment(extra=None):
    """The caller's environment without Git and Zephyr module variables, plus `extra`."""
    env = {key: value for key, value in os.environ.items()
           if not key.startswith("GIT_") and key not in MODULE_VARIABLES}
    env.update(extra or {})
    return env


def git(cwd, *args):
    subprocess.run([GIT, "-c", "user.name=test", "-c", "user.email=test@example.invalid",
                    "-c", "commit.gpgsign=false", *args],
                   cwd=cwd, check=True, capture_output=True, env=clean_environment())


def make_repo(path, files=None):
    """A Git work tree at `path` with one commit that holds `files` (name -> text)."""
    path.mkdir(parents=True, exist_ok=True)
    git(path, "-c", "init.defaultBranch=main", "init", "-q")
    for name, text in (files or {"main.c": "int main(void) { return 0; }\n"}).items():
        target = path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text)
    git(path, "add", "-A")
    git(path, "commit", "-q", "-m", "init")
    return path


@unittest.skipUnless(GIT, "git is not installed: these tests create temporary Git repositories")
class ReleaseCleanTreeTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name).resolve()

    def tearDown(self):
        self.temp.cleanup()

    def run_check(self, *args, env=None):
        return subprocess.run([sys.executable, str(SCRIPT), *map(str, args)],
                              capture_output=True, text=True,
                              env=env if env is not None else clean_environment())

    def assertRefused(self, result, *fragments):
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        for fragment in fragments:
            self.assertIn(fragment, result.stderr)

    def fake_west(self, lines):
        """Put a stand-in `west` first on PATH that prints `lines` for `west list`."""
        bin_dir = self.root / "bin"
        bin_dir.mkdir(exist_ok=True)
        west = bin_dir / "west"
        output = "".join(line + "\n" for line in lines)
        west.write_text(f"#!{sys.executable}\n"
                        "import sys\n"
                        "if sys.argv[1:2] != ['list']:\n"
                        "    sys.exit('fake west: only list is supported')\n"
                        f"sys.stdout.write({output!r})\n")
        west.chmod(0o755)
        return clean_environment({"PATH": f"{bin_dir}{os.pathsep}{os.environ.get('PATH', '')}"})

    def workspace(self):
        workspace = self.root / "workspace"
        (workspace / ".west").mkdir(parents=True)
        return workspace

    # Tracked and untracked changes

    def test_clean_project_passes(self):
        project = make_repo(self.root / "app")
        result = self.run_check("--project", project)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("OK", result.stdout)
        self.assertEqual("", result.stderr)

    def test_modified_tracked_file_is_refused(self):
        project = make_repo(self.root / "app")
        (project / "main.c").write_text("int main(void) { return 1; }\n")
        self.assertRefused(self.run_check("--project", project), "modified", "main.c")

    def test_deleted_tracked_file_is_refused(self):
        project = make_repo(self.root / "app")
        (project / "main.c").unlink()
        self.assertRefused(self.run_check("--project", project), "main.c")

    def test_staged_rename_is_refused_and_parsed(self):
        project = make_repo(self.root / "app", {"a.c": "a\n", "b.c": "b\n"})
        git(project, "mv", "a.c", "renamed.c")
        result = self.run_check("--project", project)
        self.assertRefused(result, "renamed.c")
        self.assertNotIn("untracked", result.stderr)

    def test_untracked_file_in_untracked_directory_is_refused_by_file_name(self):
        project = make_repo(self.root / "app")
        (project / "extra/deeper").mkdir(parents=True)
        (project / "extra/deeper/new.c").write_text("int x;\n")
        self.assertRefused(self.run_check("--project", project),
                           "untracked", "extra/deeper/new.c")

    def test_each_cause_is_one_line(self):
        project = make_repo(self.root / "app")
        for index in range(5):
            (project / f"new{index}.c").write_text("int x;\n")
        result = self.run_check("--project", project)
        self.assertRefused(result, "5 untracked")
        self.assertEqual(1, sum("untracked" in line for line in result.stderr.splitlines()))

    # Ignored files

    def test_ignored_file_is_refused(self):
        project = make_repo(self.root / "app", {".gitignore": "*.o\n", "main.c": "int x;\n"})
        (project / "main.o").write_text("object\n")
        self.assertRefused(self.run_check("--project", project), "ignored", "main.o")

    def test_allowed_ignored_pattern_passes(self):
        project = make_repo(self.root / "app",
                            {".gitignore": "__pycache__/\n", "scripts/tool.py": "x = 1\n"})
        (project / "scripts/__pycache__").mkdir()
        (project / "scripts/__pycache__/tool.cpython-39.pyc").write_bytes(b"\0")
        result = self.run_check("--project", project, "--allow-ignored", "__pycache__/*")
        self.assertEqual(0, result.returncode, result.stderr)

    def test_allowed_pattern_does_not_hide_other_ignored_files(self):
        project = make_repo(self.root / "app",
                            {".gitignore": "__pycache__/\n*.conf.local\n", "tool.py": "x = 1\n"})
        (project / "__pycache__").mkdir()
        (project / "__pycache__/tool.cpython-39.pyc").write_bytes(b"\0")
        (project / "prj.conf.local").write_text("CONFIG_X=y\n")
        result = self.run_check("--project", project, "--allow-ignored", "__pycache__/*")
        self.assertRefused(result, "prj.conf.local")
        self.assertNotIn("tool.cpython-39.pyc", result.stderr)

    def test_ignored_files_in_a_given_build_folder_pass(self):
        project = make_repo(self.root / "app", {".gitignore": "build/\n", "main.c": "int x;\n"})
        build = project / "build/app"
        build.mkdir(parents=True)
        (build / "zephyr_modules.txt").write_text(f'"app":"{project.as_posix()}":""\n')
        (build / "CMakeCache.txt").write_text("cache\n")
        result = self.run_check("--project", project, "--build-dir", build)
        self.assertEqual(0, result.returncode, result.stderr)

    def test_ignored_files_beside_a_given_build_folder_are_refused(self):
        project = make_repo(self.root / "app", {".gitignore": "build/\n", "main.c": "int x;\n"})
        build = project / "build/app"
        build.mkdir(parents=True)
        (build / "zephyr_modules.txt").write_text(f'"app":"{project.as_posix()}":""\n')
        (project / "build/old").mkdir()
        (project / "build/old/zephyr.bin").write_bytes(b"\0")
        self.assertRefused(self.run_check("--project", project, "--build-dir", build),
                           "build/old/zephyr.bin")

    # Paths that are not a work tree

    def test_folder_that_is_not_a_git_work_tree_is_refused(self):
        folder = self.root / "plain"
        folder.mkdir()
        self.assertRefused(self.run_check("--project", folder), "not a Git work tree")

    def test_missing_folder_is_refused(self):
        self.assertRefused(self.run_check("--project", self.root / "missing"), "missing")

    def test_subfolder_of_a_work_tree_is_refused(self):
        project = make_repo(self.root / "app", {"sub/file.c": "int x;\n"})
        self.assertRefused(self.run_check("--project", project / "sub"),
                           "not the top of a Git work tree")

    def test_work_tree_without_a_commit_is_refused(self):
        project = self.root / "app"
        project.mkdir()
        git(project, "init", "-q")
        self.assertRefused(self.run_check("--project", project), "no commit")

    # Changes that git status does not show

    def test_submodule_is_refused(self):
        project = make_repo(self.root / "app")
        commit = "1" * 40
        git(project, "update-index", "--add", "--cacheinfo", f"160000,{commit},vendor/lib")
        git(project, "commit", "-q", "-m", "add a submodule entry")
        self.assertRefused(self.run_check("--project", project), "submodule", "vendor/lib")

    def test_assume_unchanged_file_is_refused(self):
        project = make_repo(self.root / "app")
        git(project, "update-index", "--assume-unchanged", "main.c")
        (project / "main.c").write_text("int main(void) { return 1; }\n")
        self.assertRefused(self.run_check("--project", project), "assume-unchanged", "main.c")

    def test_skip_worktree_file_is_refused(self):
        project = make_repo(self.root / "app")
        git(project, "update-index", "--skip-worktree", "main.c")
        self.assertRefused(self.run_check("--project", project), "skip-worktree", "main.c")

    def test_git_variables_in_the_environment_do_not_redirect_the_check(self):
        clean = make_repo(self.root / "clean")
        dirty = make_repo(self.root / "dirty")
        (dirty / "main.c").write_text("changed\n")
        env = clean_environment({"GIT_DIR": str(clean / ".git"), "GIT_WORK_TREE": str(clean)})
        self.assertRefused(self.run_check("--project", dirty, env=env), "main.c")

    # Zephyr modules

    def test_module_variable_in_the_environment_is_refused(self):
        project = make_repo(self.root / "app")
        for variable in MODULE_VARIABLES:
            with self.subTest(variable=variable):
                env = clean_environment({variable: str(project)})
                self.assertRefused(self.run_check("--project", project, env=env), variable)

    def test_module_outside_the_checked_projects_is_refused(self):
        project = make_repo(self.root / "app", {".gitignore": "build/\n", "main.c": "int x;\n"})
        outside = make_repo(self.root / "outside-module")
        build = project / "build"
        build.mkdir()
        (build / "zephyr_modules.txt").write_text(
            f'"app":"{project.as_posix()}":""\n'
            f'"outside":"{outside.as_posix()}":"{outside.as_posix()}/zephyr"\n')
        self.assertRefused(self.run_check("--project", project, "--build-dir", build),
                           "outside", "not in a checked project")

    def test_module_in_a_folder_of_a_checked_project_passes(self):
        project = make_repo(self.root / "app", {".gitignore": "build/\n",
                                                "modules/lib/zephyr/module.yml": "name: lib\n"})
        build = project / "build"
        build.mkdir()
        (build / "zephyr_modules.txt").write_text(
            f'"lib":"{(project / "modules/lib").as_posix()}":""\n')
        result = self.run_check("--project", project, "--build-dir", build)
        self.assertEqual(0, result.returncode, result.stderr)

    def test_module_in_a_nested_repository_is_refused(self):
        project = make_repo(self.root / "app", {".gitignore": "build/\nnested/\n",
                                                "main.c": "int x;\n"})
        nested = make_repo(project / "nested")
        build = project / "build"
        build.mkdir()
        (build / "zephyr_modules.txt").write_text(f'"nested":"{nested.as_posix()}":""\n')
        self.assertRefused(self.run_check("--project", project, "--build-dir", build,
                                          "--allow-ignored", "nested/*"),
                           "nested", "not in a checked project")

    def test_build_folder_without_a_module_list_is_refused(self):
        project = make_repo(self.root / "app")
        build = self.root / "build"
        build.mkdir()
        self.assertRefused(self.run_check("--project", project, "--build-dir", build),
                           "zephyr_modules.txt")

    def test_malformed_module_list_is_refused(self):
        project = make_repo(self.root / "app")
        build = self.root / "build"
        build.mkdir()
        (build / "zephyr_modules.txt").write_text("app:/somewhere\n")
        self.assertRefused(self.run_check("--project", project, "--build-dir", build),
                           "zephyr_modules.txt", "line 1")

    # West workspace

    def test_west_projects_are_checked(self):
        workspace = self.workspace()
        make_repo(workspace / "product-x")
        dirty = make_repo(workspace / "modules/lib")
        (dirty / "main.c").write_text("changed\n")
        env = self.fake_west(["manifest\tproduct-x", "lib\tmodules/lib"])
        result = self.run_check("--workspace", workspace, env=env)
        self.assertRefused(result, "modules/lib", "main.c")
        self.assertNotIn("product-x:", result.stderr)

    def test_clean_west_workspace_passes(self):
        workspace = self.workspace()
        make_repo(workspace / "product-x")
        make_repo(workspace / "zephyr")
        env = self.fake_west(["manifest\tproduct-x", "zephyr\tzephyr"])
        result = self.run_check("--workspace", workspace, env=env)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("2 projects", result.stdout)

    def test_west_project_that_is_not_cloned_is_refused(self):
        workspace = self.workspace()
        make_repo(workspace / "product-x")
        env = self.fake_west(["manifest\tproduct-x", "hal\tmodules/hal/missing"])
        self.assertRefused(self.run_check("--workspace", workspace, env=env),
                           "modules/hal/missing")

    def test_empty_project_list_is_refused(self):
        workspace = self.workspace()
        env = self.fake_west([])
        self.assertRefused(self.run_check("--workspace", workspace, env=env), "no project")

    def test_workspace_without_west_folder_is_a_usage_error(self):
        folder = self.root / "not-a-workspace"
        folder.mkdir()
        result = self.run_check("--workspace", folder, env=self.fake_west([]))
        self.assertEqual(2, result.returncode, result.stderr)
        self.assertIn(".west", result.stderr)

    # Usage

    def test_no_project_argument_is_a_usage_error(self):
        result = self.run_check()
        self.assertEqual(2, result.returncode, result.stderr)

    def test_workspace_and_project_together_are_a_usage_error(self):
        project = make_repo(self.root / "app")
        result = self.run_check("--workspace", self.workspace(), "--project", project)
        self.assertEqual(2, result.returncode, result.stderr)

    def test_missing_git_is_a_usage_error(self):
        project = make_repo(self.root / "app")
        empty_bin = self.root / "empty-bin"
        empty_bin.mkdir()
        result = self.run_check("--project", project,
                                env=clean_environment({"PATH": str(empty_bin)}))
        self.assertEqual(2, result.returncode, result.stderr)
        self.assertIn("git", result.stderr)


if __name__ == "__main__":
    unittest.main()
