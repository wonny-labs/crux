# SPDX-License-Identifier: Apache-2.0
"""The editor tools of the Dev Container: clangd for C code navigation, and west Tab completion in bash.

clangd (the binary in the image and the VS Code extension) is the language server, as in Crux's Dev Container; it
reads the compile database of the last board build of the VS Code task. The C/C++ extension is installed for its
debugger (CMake Tools debugs with it) with its IntelliSense off, and gdb is in the image. The west completion
script comes from the west of the virtual environment, which lives in the cache volume and not in the image, so
scripts/framework/pending/devcontainer/setup.sh writes it on every run into bash-completion's user folder. Nothing here starts VS Code,
clangd or a container.
"""

import json
import pathlib
import re
import subprocess
import unittest

import yaml

from test_devcontainer import WEST_UPDATE, SetupFixture

ROOT = pathlib.Path(__file__).resolve().parents[3]
DEVCONTAINER = ROOT / "scripts/framework/pending/devcontainer"
CLANG_VERSION = "1:18.1.3-1ubuntu1"


def apt_step(text):
    joined = re.sub(r"\\\n", " ", text)
    return next(line for line in joined.splitlines() if line.startswith("RUN apt-get update"))


class Clangd(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dockerfile = (DEVCONTAINER / "Dockerfile").read_text()
        cls.config = json.loads((DEVCONTAINER / "devcontainer.json").read_text())
        cls.vscode = cls.config["customizations"]["vscode"]

    def test_the_image_installs_clangd_18_at_the_version_of_clang_tidy_and_names_it_clangd(self):
        step = apt_step(self.dockerfile)
        self.assertIn(f"clangd-18={CLANG_VERSION}", step)
        self.assertIn(f"clang-tidy-18={CLANG_VERSION}", step)
        self.assertIn("ln -sf /usr/bin/clangd-18 /usr/local/bin/clangd", step)
        self.assertLess(step.index("apt-get install"), step.index("ln -sf /usr/bin/clangd-18"))

    def test_clangd_stays_the_language_server_next_to_the_cpp_extension(self):
        # The C/C++ extension is there for its debugger. Its IntelliSense is off, the setting that the clangd
        # extension asks for when both are installed, so clangd stays the language server.
        extensions = self.vscode["extensions"]
        self.assertIn("llvm-vs-code-extensions.vscode-clangd", extensions)
        self.assertIn("ms-vscode.cpptools", extensions)
        self.assertEqual("disabled", self.vscode["settings"]["C_Cpp.intelliSenseEngine"])
        self.assertEqual(["C_Cpp.intelliSenseEngine"],
                         [key for key in self.vscode["settings"] if key.startswith("C_Cpp")])

    def test_the_image_installs_gdb(self):
        self.assertRegex(apt_step(self.dockerfile), r"\sgdb\s")

    def test_clangd_asks_the_sdk_compiler_for_its_system_headers(self):
        arguments = self.vscode["settings"]["clangd.arguments"]
        self.assertIn("--query-driver=${env:ZEPHYR_SDK_INSTALL_DIR}/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-gcc",
                      arguments)

    def test_c_files_are_formatted_by_clangd_with_the_repository_style(self):
        self.assertEqual("llvm-vs-code-extensions.vscode-clangd",
                         self.vscode["settings"]["[c]"]["editor.defaultFormatter"])
        self.assertTrue((ROOT / ".clang-format").is_file())

    def test_clangd_reads_the_compile_database_of_the_last_board_build(self):
        # The folder is the link that scripts/framework/build-board.sh points at its last build, the one the profiles use.
        config = (ROOT / "scripts" / "framework" / "pending" / "clangd").read_text()
        match = re.search(r"(?m)^  CompilationDatabase: (\S+)$", config)
        self.assertIsNotNone(match, config)
        self.assertIn("CompileFlags:", config)
        tasks = {t["label"]: t for t in json.loads((ROOT / "scripts/framework/pending/vscode" / "tasks.json").read_text())["tasks"]}
        # Board: Flash is one bash command that ends in `exec west flash -d <folder> ...`.
        flash = tasks["Board: Flash"]["args"][-1].split("exec west flash", 1)[1].split()
        self.assertEqual(match.group(1), flash[flash.index("-d") + 1])
        self.assertIn(match.group(1).split("/")[-1], (ROOT / "scripts" / "framework" / "build-board.sh").read_text())


# The GCC options that Zephyr adds to this repository's board build (framework/CMakeLists.txt and
# cmake/compiler/gcc/compiler_flags.cmake and target_arm.cmake) and that clang rejects or ignores, plus
# -fno-freestanding of native_sim builds, so that the list stays equal to Crux's.
GCC_ONLY = ["-fno-reorder-functions", "-fno-defer-pop", "--param=min-pagesize=0", "-fno-freestanding",
            "-fno-printf-return-value", "-mfp16-format=ieee"]


def remove_list(text):
    """The items of the first `Remove:` list in a clangd YAML text."""
    lines = text.splitlines()
    start = next(i for i, line in enumerate(lines) if line.strip() == "Remove:")
    items = []
    for line in lines[start + 1:]:
        if not line.strip().startswith("- "):
            break
        items.append(line.strip()[2:])
    return items


class ClangdGccOnlyFlags(unittest.TestCase):
    def test_the_repository_config_removes_the_gcc_only_flags_for_every_file(self):
        fragments = (ROOT / "scripts" / "framework" / "pending" / "clangd").read_text().split("\n---\n")
        unconditional = [f for f in fragments if "Remove:" in f]
        self.assertEqual(1, len(unconditional))
        self.assertNotIn("If:", unconditional[0])
        self.assertEqual(GCC_ONLY, remove_list(unconditional[0]))

    def test_the_image_writes_the_same_list_as_the_clangd_user_config(self):
        # Zephyr and Crux headers sit outside the repository, where .clangd does not apply.
        dockerfile = (DEVCONTAINER / "Dockerfile").read_text()
        joined = re.sub(r"\\\n", " ", dockerfile)
        step = next(line for line in joined.splitlines() if "/home/vscode/.config/clangd/config.yaml" in line)
        written = re.findall(r"'([^']*)'", step.split("printf", 1)[1])[1:]
        self.assertEqual(["CompileFlags:", "  Remove:"] + [f"    - {flag}" for flag in GCC_ONLY], written)
        # The ownership step after it gives the folder to the user of the container.
        self.assertLess(joined.index("/home/vscode/.config/clangd/config.yaml"),
                        joined.index('chown -R "$USER_UID:$USER_GID" /home/vscode'))


class RootClangdRoutesTheFrameworkSources(unittest.TestCase):
    """Crux's root .clangd (https://clangd.llvm.org/config) applies to the framework's files in this clone.

    The framework, its application, its product template and its Twister suites are built by west only, so
    they take the native_sim database of Crux's west-only sources; the Host suites under tests/framework/host
    take build/clangd like Crux's other Host sources. Every fragment that applies names the same database.
    """

    WEST_ONLY_ROOTS = ("framework", "tests/framework/fixture/image", "tests/framework/fixture/product_template", "tests/framework")

    @classmethod
    def setUpClass(cls):
        cls.fragments = list(yaml.safe_load_all((ROOT / ".clangd").read_text()))

    def databases(self, path):
        found = set()
        for fragment in self.fragments:
            condition = fragment.get("If", {})
            if "PathMatch" in condition and not any(re.fullmatch(p, path) for p in condition["PathMatch"]):
                continue
            if any(re.fullmatch(p, path) for p in condition.get("PathExclude", [])):
                continue
            if "CompilationDatabase" in fragment["CompileFlags"]:
                found.add(fragment["CompileFlags"]["CompilationDatabase"])
        return found

    def sources(self, *roots):
        listing = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--", *[f"{r}/*.c" for r in roots],
                                  *[f"{r}/*.h" for r in roots]], capture_output=True, text=True, check=True)
        return listing.stdout.split()

    def test_west_only_framework_sources_use_the_native_sim_database(self):
        sources = [s for s in self.sources(*self.WEST_ONLY_ROOTS) if not s.startswith("tests/framework/host/")]
        self.assertGreater(len(sources), 50)
        for path in sources:
            with self.subTest(path=path):
                self.assertEqual({"build/native_sim"}, self.databases(path))

    def test_the_framework_host_suites_use_build_clangd(self):
        sources = self.sources("tests/framework/host")
        self.assertTrue(sources)
        for path in sources:
            with self.subTest(path=path):
                self.assertEqual({"build/clangd"}, self.databases(path))


class BashCompletion(unittest.TestCase):
    def test_the_image_has_the_bash_completion_package(self):
        self.assertRegex(apt_step((DEVCONTAINER / "Dockerfile").read_text()), r"\sbash-completion\s")

    def setUp(self):
        self.fixture = SetupFixture()
        self.addCleanup(self.fixture.close)
        self.target = self.fixture.home / ".local" / "share" / "bash-completion" / "completions" / "west"

    def run_setup(self, **env):
        result = self.fixture.run(**env)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("", result.stdout, "setup.sh must keep the standard output clean")
        return result

    def test_setup_writes_the_west_completion_script_to_the_bash_completion_user_folder(self):
        self.run_setup()
        self.assertEqual("# west completion script for bash\n", self.target.read_text())
        self.assertIn("west completion bash", self.fixture.calls("west"))

    def test_on_the_first_run_it_is_written_after_west_update(self):
        # `completion` is a Zephyr extension command: west knows it only after west update.
        result = self.run_setup()
        self.assertNotIn("warning", result.stderr)
        log = self.fixture.calls("west")
        self.assertLess(log.index(WEST_UPDATE), log.index("west completion bash"))

    def test_it_is_written_again_on_every_run_after_the_tools_are_installed(self):
        self.run_setup()
        self.target.write_text("stale\n")
        self.run_setup()
        self.assertEqual("# west completion script for bash\n", self.target.read_text())
        log = self.fixture.calls()
        self.assertLess(next(i for i, line in enumerate(log) if line.startswith("python -m pip install")),
                        log.index("west completion bash"))

    def test_it_follows_xdg_data_home(self):
        data = self.fixture.base / "data"
        self.run_setup(XDG_DATA_HOME=str(data))
        self.assertTrue((data / "bash-completion" / "completions" / "west").is_file())

    def test_it_follows_bash_completion_user_dir(self):
        folder = self.fixture.base / "user-completions"
        self.run_setup(BASH_COMPLETION_USER_DIR=str(folder), XDG_DATA_HOME=str(self.fixture.base / "data"))
        self.assertTrue((folder / "completions" / "west").is_file())
        self.assertFalse((self.fixture.base / "data" / "bash-completion").exists())

    def test_a_failed_completion_warns_and_the_setup_goes_on_with_the_old_file_kept(self):
        self.target.parent.mkdir(parents=True)
        self.target.write_text("previous\n")
        result = self.run_setup(FAKE_COMPLETION_FAIL="1")
        self.assertIn("warning", result.stderr)
        self.assertIn("west Tab completion", result.stderr)
        self.assertEqual("previous\n", self.target.read_text())
        self.assertEqual(["west completion bash"], [n for n in self.fixture.calls("west completion")])
        self.assertTrue(self.fixture.calls("west init"), "the later steps still run")
        self.assertTrue(self.fixture.sdk_installs())
        self.assertEqual(["west"], sorted(p.name for p in self.target.parent.iterdir()))

    def test_the_completion_step_has_a_name_of_its_own(self):
        self.assertIn('step "the west Tab completion"', (DEVCONTAINER / "setup.sh").read_text())

    def test_no_shell_start_file_is_edited(self):
        text = (DEVCONTAINER / "setup.sh").read_text()
        self.assertNotIn(".bashrc >>", text)
        self.assertNotRegex(text, r">>\s*\"?\$HOME/\.bashrc")


if __name__ == "__main__":
    unittest.main()
