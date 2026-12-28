"""Every build target that a test script asks CMake to build by name is defined by a CMake file.

A renamed target otherwise fails only when the script runs, and some scripts run only in one CI job."""
import os
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
SKIP_DIRS = {".git", "build", "node_modules", ".crux-cache"}
# Targets that Zephyr or CMake itself provides, not a CMake file of this repository.
PROVIDED = {"help", "all", "clean", "rom_report", "ram_report"}

NAME = r"[A-Za-z_][A-Za-z0-9_]*"
ARRAY = re.compile(r"\btargets=\(([^)]*)\)", re.S)
BUILD_LINE = re.compile(r"cmake --build\b.*?--target((?:[ \t]+(?:\\\n[ \t]*)?[^\s\\|;&>]+)+)")
PREFIX = re.compile(r"\b(" + NAME + r"_)\$\{")


def files(top, match):
    for root, dirs, names in os.walk(REPO / top):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for name in names:
            if match(name):
                yield Path(root) / name


def cmake_texts():
    return [path.read_text(errors="replace")
            for path in files(".", lambda n: n == "CMakeLists.txt" or n.endswith(".cmake"))]


def spelled(name, texts):
    """True if a CMake file spells the name whole, or as `prefix_${item}` with the item in the same file.

    This reads text, not CMake's target graph, so it catches a renamed or removed name, not every typo."""
    for text in texts:
        if re.search(r"\b" + re.escape(name) + r"\b", text):
            return True
        for prefix in set(PREFIX.findall(text)):
            rest = name[len(prefix):]
            if name.startswith(prefix) and rest and re.search(r"\b" + re.escape(rest) + r"\b", text):
                return True
    return False


def named_targets(text):
    """The literal target names of `targets=(...)` arrays and `cmake --build ... --target ...` lines."""
    names = []
    for match in ARRAY.finditer(text):
        names += match.group(1).split()
    for match in BUILD_LINE.finditer(text):
        names += match.group(1).replace("\\\n", " ").split()
    return [n for n in names if re.fullmatch(NAME, n)]


class ScriptBuildTargets(unittest.TestCase):
    def test_the_reader_finds_arrays_and_build_lines(self):
        text = ('targets=(a_one b_two\n    c_three)\ncmake --build "$b" --target d_four e_five \\\n'
                '    f_six\ncmake --build --preset x --target "${targets[@]}"\n'
                "cmake --build \"$b\" --target help | grep -q '^x:'\n")
        self.assertEqual(["a_one", "b_two", "c_three", "d_four", "e_five", "f_six", "help"], named_targets(text))

    def test_every_target_a_script_builds_is_defined(self):
        texts = cmake_texts()
        missing = []
        for path in sorted(files("scripts", lambda n: n.endswith(".sh"))):
            for name in named_targets(path.read_text()):
                if name not in PROVIDED and not spelled(name, texts):
                    missing.append(f"{path.relative_to(REPO)}: {name}")
        self.assertEqual([], missing)


if __name__ == "__main__":
    unittest.main()
