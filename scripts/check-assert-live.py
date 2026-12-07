#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check that every host test target keeps assert() live in a Release build.

A Release build passes -DNDEBUG, which turns assert() into a no-op. Each source under tests/ that
reaches <assert.h> or <cassert>, directly or through a quoted header in the repository, must have
-UNDEBUG as its last NDEBUG option: GCC and Clang process -D and -U in command-line order. The check
reads the compile_commands.json of one or more host builds (CMAKE_EXPORT_COMPILE_COMMANDS) together;
at least one of them must compile such a source. It works on a Debug build too, because a target
without -UNDEBUG fails there as well.

Exit status: 0 pass, 1 a source loses assert(), 2 the input is unusable.
"""
import argparse
import json
from pathlib import Path
import re
import shlex
import sys

ASSERT_INCLUDE = re.compile(r"^\s*#\s*include\s*<(?:assert\.h|cassert)>", re.MULTILINE)
QUOTED_INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)
TARGET = re.compile(r"CMakeFiles/([^/]+)\.dir/")


def arguments(entry):
    if "arguments" in entry:
        return list(entry["arguments"])
    return shlex.split(entry["command"])


def include_dirs(argv, directory):
    dirs = []
    for index, arg in enumerate(argv):
        for flag in ("-I", "-iquote"):
            if arg == flag and index + 1 < len(argv):
                dirs.append(argv[index + 1])
            elif arg.startswith(flag) and len(arg) > len(flag):
                dirs.append(arg[len(flag):])
    return [(directory / d).resolve() for d in dirs]


def reaches_assert(source, dirs, root, seen=None):
    """True when the file or a quoted header inside the repository includes <assert.h>."""
    seen = set() if seen is None else seen
    if source in seen:
        return False
    seen.add(source)
    try:
        text = source.read_text(errors="replace")
    except OSError:
        return False
    if ASSERT_INCLUDE.search(text):
        return True
    for name in QUOTED_INCLUDE.findall(text):
        for base in (source.parent, *dirs):
            header = (base / name).resolve()
            if header.is_file() and root in header.parents:
                if reaches_assert(header, dirs, root, seen):
                    return True
                break
    return False


def last_ndebug_option(argv):
    """Return "-D", "-U" or None for the last option that defines or undefines NDEBUG."""
    last = None
    for index, arg in enumerate(argv):
        for flag in ("-D", "-U"):
            if arg == flag and index + 1 < len(argv):
                name = argv[index + 1]
            elif arg.startswith(flag):
                name = arg[len(flag):]
            else:
                continue
            if name.split("=", 1)[0] == "NDEBUG":
                last = flag
    return last


def target_name(entry, argv):
    output = entry.get("output")
    if output is None and "-o" in argv[:-1]:
        output = argv[argv.index("-o") + 1]
    match = TARGET.search(output or "")
    return match.group(1) if match else "unknown target"


def check(database, root):
    """Return (checked, failures) for one compile_commands.json."""
    checked, failures = 0, []
    tests = root / "tests"
    for entry in json.loads(database.read_text()):
        directory = Path(entry["directory"])
        source = (directory / entry["file"]).resolve()
        if tests not in source.parents:
            continue
        argv = arguments(entry)
        if not reaches_assert(source, include_dirs(argv, directory), root):
            continue
        checked += 1
        if last_ndebug_option(argv) != "-U":
            failures.append(f"{source.relative_to(root)} (target {target_name(entry, argv)}): "
                            "includes assert.h but -UNDEBUG is not the last NDEBUG option, "
                            "so a Release build compiles its assert() out")
    return checked, failures


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1],
                        help="repository root (default: this repository)")
    parser.add_argument("databases", nargs="+", type=Path,
                        help="compile_commands.json of one or more host builds, checked together")
    args = parser.parse_args()
    root = args.root.resolve()
    checked, failures = 0, []
    for database in args.databases:
        try:
            count, found = check(database, root)
        except (OSError, ValueError, KeyError, TypeError) as error:
            print(f"check-assert-live: cannot read {database}: {error}", file=sys.stderr)
            return 2
        checked += count
        failures.extend(found)
    if checked == 0:
        print("check-assert-live: no given database compiles a source under tests/ that includes assert.h; "
              "pass the compile_commands.json of a host build", file=sys.stderr)
        return 2
    for failure in sorted(set(failures)):
        print(failure, file=sys.stderr)
    if failures:
        print("Add -UNDEBUG to the target's compile options; see tests/README.md, "
              "'Keep assert() live in host tests'.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
