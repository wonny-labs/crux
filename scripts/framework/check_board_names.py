#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check that no C source or header of the framework names a board or an SoC (criterion 30, PORT1).

    check_board_names.py [--repo DIR]

The scope is the one of criterion 30 (specification section 8.4) and of the rule "No board name in
sources" (section 7.2), no wider:

* the framework module: every ``.c`` and ``.h`` file under ``framework/`` and ``zephyr/``;
* the application interface: every ``.c`` and ``.h`` file under ``include/``;
* the base image: the sources that ``applications/managed_controller/CMakeLists.txt`` adds to the target ``app`` outside every
  ``if()``, ``foreach()``, ``while()``, ``function()`` and ``macro()`` block or directly in the branch
  of ``if(CONFIG_CRUX_FWK)``, and the local headers
  (``#include "..."``) that they include outside every preprocessor conditional, transitively. An
  include guard (``#ifndef X`` then ``#define X`` as the first directives of a header) is not a
  conditional.

Board files, Kconfig and CMake files are outside: board names there stay under gap C12 until a
second board enters the scope (decision D9). The application template is outside too: criterion 30
does not name it, and criteria 47 to 49 cover the template. The sources of the configurations built
on the workload (``applications/managed_controller/src`` files added inside ``if(CONFIG_CRUX_CONTROLLER_WORKLOAD)``) are not the
base image.

The check is lexical. It reads code and comments alike and fails on a name of the ``NAMES`` list:
the reference board and its SoC in every spelling the repository uses, and the common board and SoC
families of Zephyr's board catalogue. It cannot know every board, so a name outside the list passes;
the list grows with the boards in scope. ``native_sim`` is Zephyr's simulation target, which the
specification names as a CI target throughout, so it is not a board name here (project-specific
reading of PORT1). Exit status: 0 when no file names a board, 1 when one does, 2 for a usage error.
"""

import argparse
import pathlib
import re
import sys

REPO = pathlib.Path(__file__).resolve().parents[2]

MODULE_TREES = ("framework", "zephyr", "include")
SUFFIXES = (".c", ".h")
APP_BUILD_FILE = "applications/managed_controller/CMakeLists.txt"
FRAMEWORK_CONDITION = "CONFIG_CRUX_FWK"

# A name starts after a character that is not a letter or digit (an underscore, a dot, a hyphen or a
# slash may precede it, as in CONFIG_SOC_MIMXRT1062 or nxp,imx-wdog) and ends before a letter, unless
# the pattern itself allows a suffix.
_START = r"(?<![A-Za-z0-9])"
NAMES = [
    # The reference board (mimxrt1060_evk, RT1060-EVKB) and its SoC (MIMXRT1062), with the i.MX RT,
    # i.MX and Kinetis families of the same vendor.
    r"mimxrt\d+\w*",
    r"i\.?mx(?:[ _-]?rt\w*|\d\w*)?",
    r"rt1[0-9]{2}[0-9x]\w*",
    r"evkb?",
    r"frdm[_-]\w+",
    r"lpcxpresso\w*",
    r"lpc\d{2,}\w*",
    r"mk\d{2}f\w*",
    r"kw\d{2}z?\w*",
    r"mcx[anw]\d+\w*",
    r"s32k\d\w*",
    # Other SoC families of Zephyr's catalogue.
    r"stm32\w*",
    r"nucleo[_-]\w+",
    r"nrf\d{2,}\w*",
    r"esp32\w*",
    r"esp8266\w*",
    r"rp2040\w*",
    r"rp2350\w*",
    r"rpi[_-]pico\w*",
    r"atsam\w+",
    r"sam[cdel]\d{2}\w*",
    r"efr32\w*",
    r"efm32\w*",
    r"xmc\d{4}\w*",
    r"psoc\d\w*",
    r"cyw\d{5}\w*",
    r"msp432\w*",
    r"cc(?:13|26|32)\d{2}\w*",
    r"r7fa\w+",
    r"ra[2468][a-z]\d\w*",
    # Board names that hold no SoC name.
    r"qemu[_-]\w+",
    r"arduino\w*",
    r"beagle\w*",
    r"teensy\w*",
    r"pinetime\w*",
    r"thingy\d+\w*",
    r"microbit\w*",
    r"blackpill\w*",
]
NAME_PATTERN = re.compile(_START + r"(?:" + "|".join(NAMES) + r")(?![A-Za-z])", re.IGNORECASE)

# The simulation target, which the specification names as a CI target and which is not a board in the
# sense of PORT1 (see the module docstring).
SIMULATION_TARGETS = re.compile(r"native_sim\w*", re.IGNORECASE)

CMAKE_COMMAND = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*\(")
BLOCK_OPEN = frozenset({"if", "foreach", "while", "function", "macro", "block"})
BLOCK_CLOSE = frozenset({"endif", "endforeach", "endwhile", "endfunction", "endmacro", "endblock"})
CMAKE_KEYWORDS = frozenset({"PRIVATE", "PUBLIC", "INTERFACE"})
DIRECTIVE = re.compile(r"^\s*#\s*(\w+)\s*(.*)$")
LOCAL_INCLUDE = re.compile(r'^"([^"]+)"')


def names_in(text):
    """The board or SoC names in a text, in order, without the simulation target."""
    cleaned = SIMULATION_TARGETS.sub(lambda m: " " * len(m.group(0)), text)
    return [m.group(0) for m in NAME_PATTERN.finditer(cleaned)]


def strip_cmake_comments(text):
    """Blank out # comments outside quoted arguments, keeping every newline."""
    out = []
    quoted = False
    i = 0
    while i < len(text):
        c = text[i]
        if quoted and c == "\\":
            out.append(text[i : i + 2])
            i += 2
            continue
        if c == '"':
            quoted = not quoted
        elif c == "#" and not quoted:
            while i < len(text) and text[i] != "\n":
                i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def cmake_commands(text):
    """Yield (name, arguments) for each command of a CMake text, in order."""
    text = strip_cmake_comments(text)
    pos = 0
    while True:
        match = CMAKE_COMMAND.search(text, pos)
        if not match:
            return
        depth = 1
        i = match.end()
        while i < len(text) and depth:
            if text[i] == "(":
                depth += 1
            elif text[i] == ")":
                depth -= 1
            i += 1
        yield match.group(1).lower(), text[match.end() : i - 1]
        pos = i


def top_level_app_sources(repo):
    """The files that applications/managed_controller/CMakeLists.txt adds to the target app for the base image.

    Those are the target_sources() calls outside every block, and those inside the branch of
    ``if(CONFIG_CRUX_FWK)`` itself (not its else() or elseif() branches, and not a
    block nested in it), which only the base image builds.
    """
    build_file = repo / APP_BUILD_FILE
    if not build_file.is_file():
        return []
    sources = []
    # One entry per open block: True while the block is the framework branch of the base image.
    blocks = []
    for name, arguments in cmake_commands(build_file.read_text()):
        if name in BLOCK_OPEN:
            blocks.append(name == "if" and arguments.split() == [FRAMEWORK_CONDITION])
        elif name in ("else", "elseif") and blocks:
            blocks[-1] = False
        elif name in BLOCK_CLOSE:
            if blocks:
                blocks.pop()
        elif name == "target_sources" and all(blocks):
            words = arguments.split()
            if words[:1] != ["app"]:
                continue
            for word in words[1:]:
                word = word.strip('"')
                if word in CMAKE_KEYWORDS or "$" in word:
                    continue
                path = (build_file.parent / word).resolve()
                if path.suffix in SUFFIXES and path.is_file():
                    sources.append(path)
    return sources


def unconditional_local_includes(path):
    """The local headers that a C file includes outside every preprocessor conditional."""
    lines = path.read_text(errors="replace").splitlines()
    directives = [m.groups() for m in (DIRECTIVE.match(line) for line in lines) if m]
    guard = None
    if (len(directives) >= 2 and directives[0][0] == "ifndef" and directives[1][0] == "define"
            and directives[0][1].split()[:1] == directives[1][1].split()[:1]):
        guard = 0
    depth = 0
    found = []
    for index, (name, rest) in enumerate(directives):
        if name in ("if", "ifdef", "ifndef"):
            if index != guard:
                depth += 1
        elif name == "endif":
            depth = max(0, depth - 1)
        elif name == "include" and depth == 0:
            match = LOCAL_INCLUDE.match(rest.strip())
            if match:
                header = (path.parent / match.group(1)).resolve()
                if header.is_file():
                    found.append(header)
    return found


def base_image_sources(repo):
    """The base image's sources and the local headers that they include unconditionally."""
    repo = repo.resolve()
    pending = top_level_app_sources(repo)
    seen = []
    while pending:
        path = pending.pop(0)
        if path in seen:
            continue
        try:
            path.relative_to(repo)
        except ValueError:
            continue
        seen.append(path)
        pending.extend(unconditional_local_includes(path))
    return seen


def scope(repo):
    """Every file that the check reads, without duplicates."""
    repo = repo.resolve()
    files = []
    for tree in MODULE_TREES:
        root = repo / tree
        if root.is_dir():
            files.extend(p.resolve() for p in sorted(root.rglob("*")) if p.is_file() and p.suffix in SUFFIXES)
    files.extend(base_image_sources(repo))
    return sorted(set(files))


def problems(repo):
    """One message per line that names a board or an SoC, and a scope that cannot be found."""
    repo = pathlib.Path(repo).resolve()
    found = []
    if not top_level_app_sources(repo):
        found.append(f"{APP_BUILD_FILE}: no base image source found")
    for path in scope(repo):
        name = path.relative_to(repo).as_posix()
        for number, line in enumerate(path.read_text(errors="replace").splitlines(), start=1):
            names = names_in(line)
            if names:
                found.append(f"{name}:{number}: names a board or an SoC: {', '.join(names)}")
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--repo", type=pathlib.Path, default=REPO, help="repository root (default: this one)")
    args = parser.parse_args(argv)
    if not args.repo.is_dir():
        print(f"check_board_names: no folder {args.repo}", file=sys.stderr)
        return 2
    found = problems(args.repo)
    for problem in found:
        print(problem, file=sys.stderr)
    if found:
        print("check_board_names: criterion 30 (PORT1): keep board and SoC names in board files; "
              "see docs/framework/design/controller-framework-spec.md section 7.2", file=sys.stderr)
        return 1
    print(f"check_board_names: {len(scope(args.repo))} files name no board or SoC")
    return 0


if __name__ == "__main__":
    sys.exit(main())
