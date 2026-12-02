# SPDX-License-Identifier: Apache-2.0
"""The editor tools of the framework in Crux's Dev Container: clangd for C code navigation.

The image, its clangd, gdb and bash completion and the VS Code extensions are Crux's (.devcontainer/), checked by
Crux's tests (tests/build/test_vscode_workspace.py, tests/build/test_devcontainer_west_completion.py). Here: Crux's
root .clangd routes the framework's sources to the right compile database, and the framework's parked clangd file
names the folder that the task Framework image: Build points at. Nothing here starts VS Code, clangd or a container.
"""

import json
import pathlib
import re
import subprocess
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[3]


class Clangd(unittest.TestCase):
    def test_clangd_reads_the_compile_database_of_the_last_board_build(self):
        # The folder is the link that scripts/framework/build-board.sh points at its last build, the one the profiles use.
        config = (ROOT / "scripts" / "framework" / "pending" / "clangd").read_text()
        match = re.search(r"(?m)^  CompilationDatabase: (\S+)$", config)
        self.assertIsNotNone(match, config)
        self.assertIn("CompileFlags:", config)
        tasks = {t["label"]: t for t in json.loads((ROOT / ".vscode" / "tasks.json").read_text())["tasks"]}
        # Framework image: Flash is one bash command that ends in `exec west flash -d <folder> ...`.
        flash = tasks["Framework image: Flash"]["args"][-1].split("exec west flash", 1)[1].split()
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


if __name__ == "__main__":
    unittest.main()
