#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail the build of a framework image when product code calls the update agent.

The update agent checks no permission: the update commands do that. So in a framework image no product
code may call <crux/update_agent.h>, or confirm an image or request a test boot through
<crux/image_state.h> (docs/update-agent-contract.md). The service functions of
<crux/update_agent_service.h> are for a product and are not refused.

The build runs this after the link of every framework image with the update agent
(framework/cmake/update_callers.cmake). It refuses an object with one of these functions in its symbol table:

- an object that the compile database lists, with a source outside components/ and framework/ of Crux
- any other object of a file that the link read, by the map of the link. That covers a target without
  EXPORT_COMPILE_COMMANDS and a prebuilt library. Every object of a library counts, also one that the link
  did not take.

The map must be that of GNU ld. The check fails on another map, because it cannot tell there what the image
holds.

It finds a mistake, and it is no protection against code that hides. It does not see a call through a
function that carries another name, a direct call of MCUboot or a direct write to flash. In an object of
link-time optimisation it looks for the names as text, so there a text with such a name is refused too.
"""

import argparse
import hashlib
import importlib.util
import io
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
    "crux_update_status_get", "crux_update_source_memory", "crux_update_previous_verify",
    "crux_image_confirm", "crux_image_request_test",
)
CRUX_SOURCE_FOLDERS = ("components", "framework")
LLVM_BITCODE = b"BC\xc0\xde"
NAMES = re.compile(rb"|".join(name.encode() for name in FUNCTIONS))
# In the map, a line for each file that the link read. The linker makes two kinds itself: its stubs, and the
# objects of link-time optimisation, which are gone after the link and come from objects that are listed too.
LOADED = re.compile(r"^LOAD (.+)$", re.MULTILINE)
MADE_BY_THE_LINKER = re.compile(r"linker stubs|.*\.(ltrans|lto)\.o")


class CheckError(Exception):
    """A file of the build cannot be read as expected. The text names the file."""


def compiled_objects(database):
    """(source, object) of each entry of the compile database whose object this build made, and the folders
    of the compiler runs."""
    found = []
    folders = {}
    try:
        for entry in json.loads(database.read_text(encoding="utf-8")):
            folder = Path(entry["directory"])
            folders[folder] = None
            output = entry.get("output")
            if output is None:
                words = entry.get("arguments") or shlex.split(entry["command"])
                output = words[words.index("-o") + 1] if "-o" in words[:-1] else None
            if output is not None and (folder / output).is_file():
                found.append((Path(os.path.realpath(folder / entry["file"])), folder / output))
    except (AttributeError, KeyError, OSError, TypeError, ValueError) as error:
        raise CheckError(f"cannot read {database}: {type(error).__name__}: {error}") from error
    return found, list(folders)


def read(path):
    try:
        return path.read_bytes()
    except OSError as error:
        raise CheckError(f"cannot read {path}: {error.strerror}") from error


def references(data, name, defined=False):
    """The functions of the list that an object refers to. With defined, also those that it defines."""
    from elftools.common.exceptions import ELFError
    from elftools.elf.elffile import ELFFile

    try:
        if data.startswith(LLVM_BITCODE):
            return {name.decode() for name in NAMES.findall(data)}
        if data.startswith(b"\x7fELF") and not NAMES.search(data):
            return set()  # Most objects, those of Zephyr among them. Symbol names are plain text in the file.
        found = set()
        for section in ELFFile(io.BytesIO(data)).iter_sections():
            if section["sh_type"] == "SHT_SYMTAB":
                found |= {symbol.name for symbol in section.iter_symbols()
                          if (defined or symbol["st_shndx"] == "SHN_UNDEF") and symbol.name in FUNCTIONS}
            elif section.name.startswith(".gnu.lto_.symtab"):
                found |= {text.decode() for text in NAMES.findall(section.data())}
        return found
    except ELFError as error:
        raise CheckError(f"cannot read the object {name}: {type(error).__name__}: {error}") from error


def archive_reader():
    """The reader of libraries of the check of the commands, and its error."""
    path = Path(__file__).resolve().parents[1] / "check-cli-commands.py"
    sys.dont_write_bytecode = True  # nothing is written into the source tree
    spec = importlib.util.spec_from_file_location("check_cli_commands", path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module  # its dataclasses look themselves up there
    spec.loader.exec_module(module)
    return module._archive_members, module.CheckError


def linked_objects(link_map, folders):
    """(name, contents) of each object in the files that the link read. The names in the map are relative to
    the folder of the link, which is one of the given folders."""
    members, archive_error = archive_reader()
    loaded = dict.fromkeys(LOADED.findall(read(link_map).decode("utf-8", "replace")))
    if not loaded:
        raise CheckError(f"{link_map} does not name the files of the link. The check reads the map of GNU ld only")
    for name in loaded:
        if MADE_BY_THE_LINKER.fullmatch(name):
            continue
        paths = {os.path.realpath(folder / name) for folder in folders if (folder / name).is_file()}
        if not paths:
            raise CheckError(f"cannot find {name}, which the link read")
        for path in map(Path, sorted(paths)):
            data = read(path)
            if not data.startswith((b"!<arch>\n", b"!<thin>\n")):
                yield str(path), data
                continue
            try:
                for member, contents in members(data, path):
                    yield f"{path}({member})", contents
            except archive_error as error:
                raise CheckError(str(error)) from error


def check(database, link_map, crux_root):
    """The number of objects from outside Crux, and one line for each that refers to the agent."""
    root = Path(os.path.realpath(crux_root))
    crux = others = 0
    found = {}
    listed = set()
    objects, folders = compiled_objects(database)
    for source, output in objects:
        data = read(output)
        listed.add(hashlib.sha256(data).digest())
        if any(source.is_relative_to(root / folder) for folder in CRUX_SOURCE_FOLDERS):
            crux += 1
            continue
        others += 1
        found.setdefault(str(source), set()).update(references(data, output))
    if crux == 0:
        raise CheckError(f"{database} lists no object of Crux from {root}, so the check cannot tell product code")
    for name, data in linked_objects(link_map, [link_map.parent, *folders]):
        if NAMES.search(data) and hashlib.sha256(data).digest() not in listed:
            found[name] = references(data, name, defined=True)
    return others, [f"{name} refers to {', '.join(f'{function}()' for function in sorted(functions))}"
                    for name, functions in found.items() if functions]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--compile-commands", type=Path, required=True)
    parser.add_argument("--map", type=Path, required=True, help="the map of the link, by GNU ld")
    parser.add_argument("--crux-root", type=Path, required=True)
    arguments = parser.parse_args()
    try:
        others, problems = check(arguments.compile_commands, arguments.map, arguments.crux_root)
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
