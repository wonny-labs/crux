#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""List every command that an image registers, and fail the build if one of them is not acceptable.

The build runs this on each image with CONFIG_CRUX_CLI_CONSOLE (components/cli/ports/zephyr/cli_commands.cmake).
It reads the built-in commands and the records of CRUX_CLI_MODULE() from the linked image, checks them, prints
the list and stores it as zephyr/crux_cli_commands.tsv. docs/cli-contract.md describes the list and its limits.

It fails on:

- a command that crux_cli_check() refuses, a built-in one included: tests/cli/command_vectors.txt keeps the two
  rule sets equal
- a permission that is not printable ASCII, which the registry takes and the list cannot show
- a module id that is malformed, a crux_ id whose source is outside components/ and framework/ of Crux, and
  another id whose source is inside
- a record that was compiled into a library of the image and is missing from the image
- one module id from two objects of the image
- a command of an application module that breaks the rules which the composition passes

An image without a record is valid. Its records are compared with the objects that the build linked or declared,
so a lost record is refused there too.

A module of the image is found by its record, so commands that a composition passes to crux_cli_init() itself
are not listed. The layout of the structures comes from the debug information of the image; without it the
check fails.
"""
import argparse
import bisect
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import shlex
import sys

# The values of <crux/cli.h>, <crux/access.h> and <crux/cli_zephyr.h>. tests/build/test_cli_commands.py compares
# them with the headers.
CHANNEL_SERIAL = 1 << 0
CHANNEL_SSH = 1 << 1
FLAG_INTERACTIVE = 1 << 2
FLAG_FORCED_CHANGE_OK = 1 << 3
ALL_FLAGS = CHANNEL_SERIAL | CHANNEL_SSH | FLAG_INTERACTIVE | FLAG_FORCED_CHANGE_OK
ACCESS_SESSION = 1
ACCESS_PERMISSION = 2
PERMISSION_MAX = 63
ID_MAX = 24

RESERVED_PREFIX = "crux_"
CRUX_SOURCE_FOLDERS = ("components", "framework")
COLUMNS = ("module", "command", "access", "permission", "channels", "flags", "min_args", "max_args")

BUILTINS_SYMBOL = "crux_cli_builtin_commands"
LIST_START = "_crux_cli_module_list_start"
LIST_END = "_crux_cli_module_list_end"
RECORD_SECTION = re.compile(rb"\._crux_cli_module\.static\.([A-Za-z0-9_]+)_\0")
# The symbol of a record. The type crux_cli_module_t is in the debug information of every user of the header.
# A wrong id counts too: the check must see the record to refuse it.
RECORD_SYMBOL = re.compile(rb"(?<![A-Za-z0-9_])crux_cli_module_(?!t(?![A-Za-z0-9_]))[A-Za-z0-9_]+")
LLVM_BITCODE = b"BC\xc0\xde"
# Bitcode has its strings side by side, so no pattern finds the end of a symbol there. Only a record names this.
BITCODE_RECORD = b"._crux_cli_module.static."
# R_*_RELATIVE: the only dynamic relocation that a pointer in a record or a table can need.
RELATIVE = {"EM_X86_64": 8, "EM_386": 8, "EM_ARM": 23, "EM_AARCH64": 1027, "EM_RISCV": 3}

NAME = re.compile(r"[a-z0-9-]+(?: [a-z0-9-]+)?")
MODULE_ID = re.compile(rf"[a-z0-9_]{{1,{ID_MAX}}}")
PRINTABLE = re.compile(r"[ -~]*")


class CheckError(Exception):
    """The image, or a file that describes it, cannot be read as expected. The text names the file."""


@dataclass
class Command:
    name: str | None
    summary: str | None
    access: int
    permission: str | None
    min_args: int
    max_args: int
    flags: int
    has_handler: bool


@dataclass
class Module:
    id: str | None  # None for the built-in commands
    commands: list


@dataclass
class Image:
    builtins: Module
    modules: list


# The rules. They take plain data.


def escaped(text):
    """A text of the image as the build log may show it."""
    return text.encode("unicode_escape").decode("ascii")


def shown(text):
    return "(null)" if text is None else f"'{escaped(text)}'"


def label(module, command):
    if module.id is None:
        return f"the built-in command {shown(command.name)}"
    return f"command {shown(command.name)} of module {escaped(module.id)}"


def command_fault(command, tokens_max):
    """Why crux_cli_check() refuses this command by itself, or None."""
    if command.name is None or not NAME.fullmatch(command.name):
        return "needs a name of one or two words of a-z, 0-9 and '-', with one space between them"
    if command.summary is None or not PRINTABLE.fullmatch(command.summary):
        return "needs a summary of printable ASCII"
    if not command.has_handler:
        return "has no handler"
    if command.access not in (ACCESS_SESSION, ACCESS_PERMISSION):
        return f"has no known access class ({command.access})"
    if command.access == ACCESS_SESSION and command.permission is not None:
        return "is session-only and names a permission"
    if command.access == ACCESS_PERMISSION:
        if not command.permission:
            return "needs a permission"
        if len(command.permission) > PERMISSION_MAX:
            return f"has a permission of more than {PERMISSION_MAX} bytes"
    if command.min_args > command.max_args:
        return f"has a minimum argument count ({command.min_args}) above its maximum ({command.max_args})"
    if len(command.name.split(" ")) + command.max_args > tokens_max:
        return (f"takes too many arguments: its words and {command.max_args} arguments are more than the "
                f"{tokens_max} tokens of a line")
    if command.flags & ~ALL_FLAGS:
        return f"has unknown flags (0x{command.flags:x})"
    if not command.flags & (CHANNEL_SERIAL | CHANNEL_SSH):
        return "is on no channel"
    return None


def names_clash(one, other):
    """The same name, or a one-word name that is the first word of the other."""
    if one is None or other is None:
        return False
    return one == other or one.startswith(other + " ") or other.startswith(one + " ")


def table_problems(builtins, modules, tokens_max):
    """What crux_cli_check() refuses, as (index of the module, message), in its order. The built-in commands come
    first, and their index is None."""
    problems = []
    earlier = []
    for index, module in ((None, builtins), *enumerate(modules)):
        for command in module.commands:
            fault = command_fault(command, tokens_max)
            if fault is None:
                other = next((pair for pair in earlier if names_clash(pair[1].name, command.name)), None)
                if other is not None:
                    fault = f"clashes with {label(*other)}"
            if fault is not None:
                problems.append((index, f"{label(module, command)} {fault}"))
            earlier.append((module, command))
    return problems


def permission_problems(modules):
    """A rule of the list only: crux_cli_check() takes any byte in a permission."""
    return [f"{label(module, command)} has a permission that is not printable ASCII ({shown(command.permission)})"
            for module in modules for command in module.commands
            if command.permission is not None and not PRINTABLE.fullmatch(command.permission)]


def id_problems(modules):
    problems = []
    for module in modules:
        if not MODULE_ID.fullmatch(module.id):
            problems.append(f"module id {shown(module.id)} is not 1 to {ID_MAX} bytes of a-z, 0-9 and '_'")
        if not module.commands:
            problems.append(f"module {shown(module.id)} has no command")
    return problems


def source_problems(modules, sources, crux_root):
    """The prefix crux_ is for Crux's own modules, and the place of the source decides, because a naming rule
    alone cannot stop a product. sources gives the source files of each id."""
    root = Path(os.path.realpath(crux_root))
    problems = []
    for module in modules:
        name = escaped(module.id)
        reserved = module.id.startswith(RESERVED_PREFIX)
        paths = [Path(os.path.realpath(source)) for source in sources.get(module.id, [])]
        if reserved and not paths:
            problems.append(f"module {name}: the prefix {RESERVED_PREFIX} is reserved for Crux, and the build "
                            "lists no source for this record")
        for path in paths:
            inside = any(path.is_relative_to(root / folder) for folder in CRUX_SOURCE_FOLDERS)
            if reserved and not inside:
                problems.append(f"module {name} ({path}): the prefix {RESERVED_PREFIX} is reserved for sources "
                                "under components/ and framework/ of Crux")
            elif inside and not reserved:
                problems.append(f"module {name} ({path}): the id of a Crux module must start with "
                                f"{RESERVED_PREFIX}")
    return problems


def application_problems(modules, permissions, ssh, ssh_refused_by):
    """The rules for modules other than Crux's own, which the composition passes."""
    problems = []
    for module in modules:
        if module.id.startswith(RESERVED_PREFIX):
            continue
        for command in module.commands:
            where = label(module, command)
            if permissions and (command.access != ACCESS_PERMISSION or command.permission not in permissions):
                problems.append(f"{where} needs the permission {' or '.join(permissions)}")
            if permissions and command.flags & FLAG_FORCED_CHANGE_OK:
                problems.append(f"{where} may not run during a forced password change")
            if ssh and ssh_refused_by and command.flags & CHANNEL_SSH:
                problems.append(f"{where} is on the SSH channel, which {ssh_refused_by}=n refuses for application "
                                "commands")
    return problems


def render(builtins, modules, ssh):
    """The list: built-in commands, then Crux's modules, then the application's, each sorted by id."""
    channels = [(CHANNEL_SERIAL, "serial")] + ([(CHANNEL_SSH, "ssh")] if ssh else [])
    flags = [(FLAG_INTERACTIVE, "interactive"), (FLAG_FORCED_CHANGE_OK, "forced-change-ok")]

    def names(value, known):
        return ",".join(name for bit, name in known if value & bit) or "-"

    lines = ["\t".join(COLUMNS)]
    ordered = sorted(modules, key=lambda module: (not module.id.startswith(RESERVED_PREFIX), module.id))
    for module in (builtins, *ordered):
        for command in module.commands:
            access = "permission" if command.access == ACCESS_PERMISSION else "session"
            lines.append("\t".join((module.id or "-", command.name, access, command.permission or "-",
                                    names(command.flags, channels), names(command.flags, flags),
                                    str(command.min_args), str(command.max_args))))
    return "\n".join(lines) + "\n"


# The image.


class _Memory:
    """The contents of a linked image by address."""

    def __init__(self, elf):
        self.order = "little" if elf.little_endian else "big"
        self.pointer_size = elf.elfclass // 8
        self.relative = RELATIVE.get(elf["e_machine"])
        # .bss and thread-local sections can share addresses with the sections after them, and have no contents
        # that a table could use.
        self.sections = sorted(
            ((section["sh_addr"], section["sh_addr"] + section["sh_size"], section) for section in elf.iter_sections()
             if section["sh_flags"] & 0x2 and not section["sh_flags"] & 0x400 and section["sh_size"] > 0
             and section["sh_type"] != "SHT_NOBITS"), key=lambda entry: entry[0])
        self.starts = [entry[0] for entry in self.sections]
        self.contents = {}
        self.relocations = {}
        if elf["e_type"] == "ET_DYN":
            for section in elf.iter_sections():
                if section["sh_type"] in ("SHT_RELA", "SHT_REL") and section["sh_flags"] & 0x2:
                    for relocation in section.iter_relocations():
                        self.relocations[relocation["r_offset"]] = relocation

    def _section(self, address):
        index = bisect.bisect_right(self.starts, address) - 1
        if index < 0 or address >= self.sections[index][1]:
            raise CheckError(f"the image has no contents at 0x{address:x}")
        start, _, section = self.sections[index]
        if start not in self.contents:
            self.contents[start] = section.data()
        return self.contents[start], address - start

    def read(self, address, size):
        data, offset = self._section(address)
        if offset + size > len(data):
            raise CheckError(f"the image has no {size} bytes at 0x{address:x}")
        return data[offset:offset + size]

    def integer(self, address, size):
        return int.from_bytes(self.read(address, size), self.order)

    def pointer(self, address):
        value = self.integer(address, self.pointer_size)
        relocation = self.relocations.get(address)
        if relocation is None:
            return value
        if relocation["r_info_type"] != self.relative:
            raise CheckError(f"unexpected relocation of type {relocation['r_info_type']} at 0x{address:x}")
        return relocation["r_addend"] if relocation.is_RELA() else value

    def text(self, address):
        """The string that the pointer at this address points to, or None for a null pointer."""
        target = self.pointer(address)
        if target == 0:
            return None
        data, offset = self._section(target)
        end = data.find(b"\0", offset)
        if end < 0:
            raise CheckError(f"the text at 0x{target:x} has no end")
        return data[offset:end].decode("latin-1")


class _Layout:
    """The size of a structure and the offsets of the members that the check reads, from the debug information."""

    TYPE_STEPS = 32  # typedefs and qualifiers between a member and its type. A damaged file can hold a loop.

    def __init__(self, typedef, pointers, integers):
        self.name = typedef.attributes["DW_AT_name"].value.decode("utf-8", "replace")
        structure = self._resolve(typedef, "the structure")
        self.size = self._number(structure, "DW_AT_byte_size", "the structure")
        members = {member.attributes["DW_AT_name"].value: member for member in structure.iter_children()
                   if member.tag == "DW_TAG_member" and "DW_AT_name" in member.attributes}
        self.offsets = {}
        self.sizes = {}  # of the integers only
        for name in (*pointers, *integers):
            member = members.get(name.encode())
            if member is None:
                self._refuse(name)
            self.offsets[name] = self._number(member, "DW_AT_data_member_location", name)
            size = 1
            if name in integers:
                size = self.sizes[name] = self._number(self._resolve(member, name), "DW_AT_byte_size", name)
                if size not in (1, 2, 4, 8):
                    self._refuse(name)
            # Every member lies inside the structure, so the size of the structure is above zero too.
            if self.offsets[name] < 0 or self.offsets[name] + size > self.size:
                self._refuse(name)

    def _refuse(self, what):
        raise CheckError(f"cannot use the debug information about {what} of {escaped(self.name)}")

    def _number(self, die, attribute, what):
        value = die.attributes[attribute].value if attribute in die.attributes else None
        if not isinstance(value, int):
            self._refuse(what)
        return value

    def _resolve(self, die, what):
        for _ in range(self.TYPE_STEPS):
            if "DW_AT_byte_size" in die.attributes:
                return die
            if "DW_AT_type" not in die.attributes:
                break
            die = die.get_DIE_from_attribute("DW_AT_type")
        return self._refuse(what)

    def integer(self, memory, base, member):
        return memory.integer(base + self.offsets[member], self.sizes[member])

    def address(self, base, member):
        return base + self.offsets[member]


# The members that the check reads, as (pointers, integers).
MEMBERS = {
    b"crux_cli_command_t": (("name", "summary", "permission", "handler"),
                            ("access_class", "min_args", "max_args", "flags")),
    b"crux_cli_module_t": (("id", "table"), ("count",)),
}


def _layouts(elf, names):
    """The layouts of these typedefs. A unit is in the image only if some of its code or data is. The two files
    named below nearly always are, so the others are read only when a layout is still missing."""
    found = {}
    if elf.get_section_by_name(".debug_info") or elf.get_section_by_name(".zdebug_info"):
        units = [unit.get_top_DIE() for unit in elf.get_dwarf_info().iter_CUs()]

        def later(top):
            name = top.attributes.get("DW_AT_name")
            return name is None or not name.value.endswith((b"cli_modules.c", b"cli_commands.c"))

        for top in sorted(units, key=later):
            if found.keys() >= names:
                return found
            for die in top.iter_children():
                name = die.attributes.get("DW_AT_name")
                if die.tag == "DW_TAG_typedef" and name is not None and name.value in names - found.keys():
                    found[name.value] = _Layout(die, *MEMBERS[name.value])
        if found.keys() >= names:
            return found
    raise CheckError("the image has no debug information about the command tables, which the check reads the "
                     "layout from: build it with debug information (-g)")


def read_image(path):
    """The built-in commands and the records of a linked image."""
    from elftools.elf.elffile import ELFFile

    try:
        with open(path, "rb") as stream:
            return _read_elf(ELFFile(stream))
    except CheckError as error:
        raise CheckError(f"{path}: {error}") from error
    except Exception as error:  # pyelftools raises many types, KeyError and AttributeError too, on a damaged file
        raise CheckError(f"{path}: cannot read the image: {type(error).__name__}: {error}") from error


def _read_elf(elf):
    if elf["e_type"] not in ("ET_EXEC", "ET_DYN"):
        raise CheckError("is a relocatable file or of another kind, not a linked image")
    table = elf.get_section_by_name(".symtab")
    if table is None:
        raise CheckError("the image has no symbols: it is stripped")
    symbols = {}
    for symbol in table.iter_symbols():
        if symbol.name in (BUILTINS_SYMBOL, LIST_START, LIST_END) and symbol["st_shndx"] != "SHN_UNDEF":
            symbols[symbol.name] = symbol
    # The final link of native_sim drops the section with both symbols when it is empty, or when nothing reads it
    # (scripts/native_simulator/Makefile of Zephyr makes the symbols local). object_problems() finds a record that
    # was lost that way.
    if LIST_START not in symbols and LIST_END not in symbols:
        start = end = None
    else:
        for name in (LIST_START, LIST_END):
            if name not in symbols:
                raise CheckError(f"the image has no symbol {name}: the section of the module records is damaged")
        start, end = symbols[LIST_START]["st_value"], symbols[LIST_END]["st_value"]

    memory = _Memory(elf)
    names = {b"crux_cli_command_t"} if BUILTINS_SYMBOL in symbols else set()
    if start != end:
        names |= MEMBERS.keys()
    layouts = _layouts(elf, names)
    command_layout, module_layout = (layouts.get(name) for name in MEMBERS)

    def command_at(base):
        return Command(
            name=memory.text(command_layout.address(base, "name")),
            summary=memory.text(command_layout.address(base, "summary")),
            access=command_layout.integer(memory, base, "access_class"),
            permission=memory.text(command_layout.address(base, "permission")),
            min_args=command_layout.integer(memory, base, "min_args"),
            max_args=command_layout.integer(memory, base, "max_args"),
            flags=command_layout.integer(memory, base, "flags"),
            has_handler=memory.pointer(command_layout.address(base, "handler")) != 0)

    def commands_at(base, count):
        if count:
            memory.read(base, count * command_layout.size)  # the whole table, before any of it is used
        return [command_at(base + index * command_layout.size) for index in range(count)]

    modules = []
    if start != end:
        if end < start or (end - start) % module_layout.size:
            raise CheckError(f"the section of the module records has {end - start} bytes, which is no whole number "
                             "of records")
        memory.read(start, end - start)
        for base in range(start, end, module_layout.size):
            module_id = memory.text(module_layout.address(base, "id"))
            try:
                commands = commands_at(memory.pointer(module_layout.address(base, "table")),
                                       module_layout.integer(memory, base, "count"))
            except CheckError as error:
                raise CheckError(f"module {escaped(module_id or '')}: {error}") from error
            modules.append(Module(module_id or "", commands))

    builtins = []
    if BUILTINS_SYMBOL in symbols:
        symbol = symbols[BUILTINS_SYMBOL]
        if symbol["st_size"] == 0 or symbol["st_size"] % command_layout.size:
            raise CheckError(f"the table of the built-in commands has {symbol['st_size']} bytes, which is no whole "
                             "number of commands")
        builtins = commands_at(symbol["st_value"], symbol["st_size"] // command_layout.size)
    elif modules:
        raise CheckError("the image has module records and no command registry: it never calls crux_cli_init()")
    return Image(Module(None, builtins), modules)


# What the build compiled and linked.


def _read(path):
    try:
        return path.read_bytes()
    except OSError as error:
        raise CheckError(f"cannot read {path}: {error.strerror}") from error


def _archive_members(data, path):
    """(name, contents) of each member of an ar archive, thin ones included."""
    thin = data.startswith(b"!<thin>\n")
    names = b""
    offset = 8
    while offset + 60 <= len(data):
        header = data[offset:offset + 60]
        if header[58:60] != b"`\n":
            raise CheckError(f"cannot read the library {path}")
        name = header[:16].rstrip()
        if not re.fullmatch(rb"\d+ *", header[48:58]):
            raise CheckError(f"cannot read the library {path}")
        size = int(header[48:58])
        offset += 60
        special = name in (b"/", b"//", b"/SYM64/")
        contents = b"" if thin and not special else data[offset:offset + size]
        if not thin or special:
            offset += size + size % 2
        if name == b"//":
            names = contents
            continue
        if special:
            continue
        if re.fullmatch(rb"/\d+", name):
            name = names[int(name[1:]):].split(b"\n", 1)[0]
        name = name.rstrip(b"/").decode("utf-8", "replace")
        yield name, _read(path.parent / name) if thin else contents


def _record_ids(data):
    """The ids of the records in an object. None if link-time optimisation hides them."""
    if data.startswith(LLVM_BITCODE):
        return None if BITCODE_RECORD in data else set()
    if not RECORD_SYMBOL.search(data):
        return set()
    if b".gnu.lto_" in data:
        return None
    return {match.group(1).decode() for match in RECORD_SECTION.finditer(data)}


@dataclass
class _Build:
    sources: dict  # id -> source files that define it
    linked: dict  # id -> for each object of the image that defines it, the source and the library
    problems: list


def _compiled_objects(path):
    """(folder, source, object) of each entry of compile_commands.json. The object can be None."""
    objects = []
    try:
        entries = json.loads(_read(path))
        if not isinstance(entries, list):
            raise ValueError("it holds no list")
        for entry in entries:
            folder = Path(entry["directory"])
            output = entry.get("output")
            if output is None:
                words = entry.get("arguments") or shlex.split(entry["command"])
                output = words[words.index("-o") + 1] if "-o" in words[:-1] else None
            objects.append((folder, folder / entry["file"], None if output is None else folder / output))
    except (AttributeError, KeyError, TypeError, ValueError) as error:
        raise CheckError(f"cannot read {path}: {type(error).__name__}: {error}") from error
    return objects


def _read_build(arguments):
    """The records that the build compiled, and those among them that belong to the image."""
    sources = {}
    compiled = {}  # contents of an object -> its source
    hidden = set()
    folders = [arguments.map.parent]
    for folder, source, output in _compiled_objects(arguments.compile_commands):
        if folder not in folders:
            folders.append(folder)
        if output is None or not output.is_file():
            continue  # no object, or a target that this build does not make
        data = _read(output)
        ids = _record_ids(data)
        if ids is None:
            hidden.add(source)
        elif ids:
            compiled.setdefault(data, source)
        for module_id in ids or ():
            sources.setdefault(module_id, []).append(source)

    def find(name):
        return next((folder / name for folder in folders if (folder / name).is_file()), None)

    # An object belongs to the image when the link reads its library, or when the build declares the library as
    # part of the image. An application that declares a Zephyr library too late is in the second group only:
    # Zephyr has chosen the libraries of the link by then. An object in neither group is compiled for another
    # purpose.
    loaded = re.findall(r"^LOAD (.+)$", _read(arguments.map).decode("utf-8", "replace"), re.MULTILINE)
    problems = [f"{source}: link-time optimisation hides this module record from the check. Compile the file "
                "without it (-fno-lto)" for source in sorted(hidden)]
    linked = {}
    seen = set()
    for name in dict.fromkeys([*loaded, *arguments.library]):
        path = find(name)
        if path is None:
            if name in loaded and name.endswith(".a"):
                problems.append(f"cannot find the library {name}, which the link read")
            continue
        if os.path.realpath(path) in seen:
            continue
        seen.add(os.path.realpath(path))
        data = _read(path)
        if b"crux_cli_module" not in data and not data.startswith(b"!<thin>\n"):
            continue
        is_archive = data.startswith((b"!<arch>\n", b"!<thin>\n"))
        for member, contents in _archive_members(data, path) if is_archive else [(path.name, data)]:
            ids = _record_ids(contents)
            if ids is None and not hidden:
                problems.append(f"{path}({member}): link-time optimisation hides this module record from the check")
            source = compiled.get(contents, member)
            where = f"{source} in {path.name}" if is_archive else str(source)
            for module_id in ids or ():
                linked.setdefault(module_id, []).append(where)
    if not loaded:  # the map of another linker: every record that was compiled counts
        for module_id, paths in sources.items():
            linked.setdefault(module_id, [str(path) for path in paths])
    return _Build(sources, linked, problems)


def object_problems(modules, build):
    """Compare the records of the image with the objects that define them. One id has one symbol, so the image
    holds at most one record of it, and that record says nothing about a second object."""
    present = {module.id for module in modules}
    problems = []
    for module_id, objects in sorted(build.linked.items()):
        if len(objects) > 1:
            problems.append(f"module {module_id} is defined more than once: {', '.join(sorted(objects))}. Give each "
                            "module its own id")
        if module_id not in present:
            problems.append(f"module {module_id} ({', '.join(sorted(objects))}) is compiled and not in the image, "
                            "because its library is not linked whole, or because nothing in a native_sim image "
                            "calls crux_cli_zephyr_modules(). Add the file of the record to the application with "
                            "target_sources(app PRIVATE ...), or to a library of a Zephyr module")
    return problems


class _Parser(argparse.ArgumentParser):
    def convert_arg_line_to_args(self, arg_line):
        """An argument file has one argument on each line, so a path may hold a space."""
        return [arg_line] if arg_line else []


def main(argv=None):
    parser = _Parser(description=__doc__.split("\n", 1)[0], fromfile_prefix_chars="@", allow_abbrev=False)
    parser.add_argument("--elf", type=Path, required=True, help="the linked image")
    parser.add_argument("--map", type=Path, required=True, help="the map of its link")
    parser.add_argument("--compile-commands", type=Path, required=True)
    parser.add_argument("--crux-root", type=Path, required=True, help="the folder that holds components/")
    parser.add_argument("--output", type=Path, required=True, help="where to store the list")
    parser.add_argument("--tokens-max", type=int, required=True, help="CONFIG_CRUX_CLI_TOKENS_MAX")
    parser.add_argument("--library", action="append", default=[],
                        help="a library that the build declares as part of the image")
    parser.add_argument("--ssh", action="store_true", help="the image has the SSH channel")
    parser.add_argument("--modules-max", type=int, help="the most modules that the composition collects")
    parser.add_argument("--application-permission", action="append", default=[],
                        help="a permission that an application command may name; with none, any will do")
    parser.add_argument("--application-ssh-refused-by", metavar="OPTION",
                        help="refuse application commands on SSH, and name this option in the message")
    arguments = parser.parse_args(argv)

    arguments.output.unlink(missing_ok=True)  # a refused image leaves no list of an earlier build
    problems = []
    try:
        image = read_image(arguments.elf)
        build = _read_build(arguments)
        modules = image.modules
        problems += id_problems(modules)
        problems += [message for _, message in table_problems(image.builtins, modules, arguments.tokens_max)]
        problems += permission_problems([image.builtins, *modules])
        problems += source_problems(modules, build.sources, arguments.crux_root)
        problems += application_problems(modules, arguments.application_permission, arguments.ssh,
                                         arguments.application_ssh_refused_by)
        problems += object_problems(modules, build) + build.problems
        if arguments.modules_max is not None and len(modules) > arguments.modules_max:
            problems.append(f"the image has {len(modules)} modules with commands, and the composition takes at most "
                            f"{arguments.modules_max}")
    except ImportError:
        problems.append("needs pyelftools, which Zephyr's Python requirements install")
    except CheckError as error:
        problems.append(str(error))
    if problems:
        for problem in problems:
            print(f"check-cli-commands: {problem}", file=sys.stderr)
        return 1

    text = render(image.builtins, modules, arguments.ssh)
    arguments.output.write_bytes(text.encode("ascii"))
    print(f"Commands of this image ({arguments.output}):\n{text}", end="")
    return 0


if __name__ == "__main__":
    sys.exit(main())
