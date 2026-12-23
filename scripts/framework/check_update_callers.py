#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail the build of a framework image when product code calls the update agent.

The update agent checks no permission: the update commands do that. So in a framework image no product
code may call <crux/update_agent.h>, or confirm an image or request a test boot through
<crux/image_state.h> (docs/update-agent-contract.md). The service functions of
<crux/update_agent_service.h> are for a product and are not refused.

The build runs this after the link of every framework image with the update agent
(framework/cmake/update_callers.cmake). It reads the build's compile database and refuses an object that
refers to one of these functions and whose source is outside components/ and framework/ of Crux.

It finds a mistake, and it is no protection against code that hides. It does not see a prebuilt library, a
direct call of MCUboot or a direct write to flash. In an object of link-time optimisation it looks for
the names as text, so there a text with such a name is refused too.
"""

import argparse
import json
import os
import re
import shlex
import sys
from pathlib import Path

# A test compares the list with the two headers.
FUNCTIONS = (
    "crux_update_start", "crux_update_begin", "crux_update_cancel", "crux_update_confirm",
    "crux_update_acknowledge", "crux_update_reset_prepare", "crux_update_reset_abandon",
    "crux_update_status_get", "crux_update_source_memory",
    "crux_image_confirm", "crux_image_request_test",
)
CRUX_SOURCE_FOLDERS = ("components", "framework")
LLVM_BITCODE = b"BC\xc0\xde"
NAMES = re.compile(rb"|".join(name.encode() for name in FUNCTIONS))


class CheckError(Exception):
    """A file of the build cannot be read as expected. The text names the file."""


def compiled_objects(database):
    """(source, object) of each entry of the compile database whose object this build made."""
    found = []
    try:
        for entry in json.loads(database.read_text(encoding="utf-8")):
            folder = Path(entry["directory"])
            output = entry.get("output")
            if output is None:
                words = entry.get("arguments") or shlex.split(entry["command"])
                output = words[words.index("-o") + 1] if "-o" in words[:-1] else None
            if output is not None and (folder / output).is_file():
                found.append((Path(os.path.realpath(folder / entry["file"])), folder / output))
    except (AttributeError, KeyError, OSError, TypeError, ValueError) as error:
        raise CheckError(f"cannot read {database}: {type(error).__name__}: {error}") from error
    return found


def references(path):
    """The functions of the list that an object refers to and does not define."""
    from elftools.common.exceptions import ELFError
    from elftools.elf.elffile import ELFFile

    try:
        data = path.read_bytes()
        if data.startswith(LLVM_BITCODE):
            return {name.decode() for name in NAMES.findall(data)}
        if data.startswith(b"\x7fELF") and not NAMES.search(data):
            return set()  # Most objects, those of Zephyr among them. Symbol names are plain text in the file.
        found = set()
        with path.open("rb") as stream:
            for section in ELFFile(stream).iter_sections():
                if section["sh_type"] == "SHT_SYMTAB":
                    found |= {symbol.name for symbol in section.iter_symbols()
                              if symbol["st_shndx"] == "SHN_UNDEF" and symbol.name in FUNCTIONS}
                elif section.name.startswith(".gnu.lto_.symtab"):
                    found |= {name.decode() for name in NAMES.findall(section.data())}
        return found
    except (ELFError, OSError) as error:
        raise CheckError(f"cannot read the object {path}: {type(error).__name__}: {error}") from error


def check(database, crux_root):
    """The number of objects from outside Crux, and one line for each that refers to the agent."""
    root = Path(os.path.realpath(crux_root))
    crux = others = 0
    problems = []
    for source, output in compiled_objects(database):
        if any(source.is_relative_to(root / folder) for folder in CRUX_SOURCE_FOLDERS):
            crux += 1
            continue
        others += 1
        names = sorted(references(output))
        if names:
            problems.append(f"{source} refers to {', '.join(f'{name}()' for name in names)}")
    if crux == 0:
        raise CheckError(f"{database} lists no object of Crux from {root}, so the check cannot tell product code")
    return others, problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--compile-commands", type=Path, required=True)
    parser.add_argument("--crux-root", type=Path, required=True)
    arguments = parser.parse_args()
    try:
        others, problems = check(arguments.compile_commands, arguments.crux_root)
    except CheckError as error:
        print(f"update caller check: {error}", file=sys.stderr)
        return 1
    if problems:
        print("update caller check: product code of a framework image must not call the update agent, which "
              "checks no permission.\nLet an operator use the update commands instead "
              "(docs/update-agent-contract.md):", file=sys.stderr)
        for problem in problems:
            print(f"  {problem}", file=sys.stderr)
        return 1
    print(f"update caller check passed: objects from outside Crux: {others}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
