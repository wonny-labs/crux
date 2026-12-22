# SPDX-License-Identifier: Apache-2.0
"""Small ELF images with command records, for tests/build/test_cli_commands.py.

An image holds the real registry and built-in commands of components/cli and the records that a test
writes with the real CRUX_CLI_MODULE(). It is linked as Zephyr links one: some archives whole, others by
reference, with unused sections removed and a map. It is only read, never run, so the functions that the
built-in commands call stay undefined.
"""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
CLI = ROOT / "components/cli"
SCRIPT = ROOT / "scripts/check-cli-commands.py"
INCLUDES = [CLI / "src", CLI / "include", CLI / "adapter", CLI / "ports/zephyr/include",
            ROOT / "components/access/include", ROOT / "components/access/adapter"]
CORE = [CLI / "src/cli_commands.c", CLI / "src/cli_registry.c", CLI / "ports/zephyr/cli_modules.c"]

# What the three Zephyr headers of <crux/cli_zephyr.h> give it at the pin, with the same section names. The
# explicit alignment of a record is Zephyr's too (Z_DECL_ALIGN). Without it, GCC on x86-64 aligns a record of 24
# bytes to 16, and the records are no array.
STAND_INS = {
    "zephyr/toolchain.h": "#define BUILD_ASSERT(EXPR, MSG...) _Static_assert((EXPR), \"\" MSG)\n",
    "zephyr/sys/util.h": "#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))\n",
    "zephyr/sys/iterable_sections.h": """
#define TYPE_SECTION_ITERABLE(type, varname, secname, section_postfix) \\
    __attribute__((aligned(__alignof__(type)))) type varname \\
    __attribute__((section("._" #secname ".static." #section_postfix "_"), used))
#define TYPE_SECTION_START(secname) _##secname##_list_start
#define TYPE_SECTION_START_EXTERN(type, secname) extern type _##secname##_list_start[]
#define TYPE_SECTION_COUNT(type, secname, dst) do { \\
    extern type _##secname##_list_start[]; extern type _##secname##_list_end[]; \\
    *(dst) = (size_t)(_##secname##_list_end - _##secname##_list_start); } while (0)
""",
}
SECTION = """SECTIONS {
  crux_cli_module_area : {
    _crux_cli_module_list_start = .;
    KEEP(*(SORT_BY_NAME(._crux_cli_module.static.*)))
    _crux_cli_module_list_end = .;
  }
} INSERT AFTER .data;
"""
MAIN = """
#include <crux/cli_zephyr.h>
volatile int in_data = 1; /* the section list goes in after .data */
int main(void)
{
    size_t count = (size_t)in_data;
    const crux_cli_module_t *modules = crux_cli_zephyr_modules(&count);
    return (int)crux_cli_init(&modules->table, &modules->count, count);
}
"""
# A composition that never reads the records: the link drops cli_modules.c with its debug information.
MAIN_WITHOUT_RECORDS = """
#include <crux/cli.h>
volatile int in_data = 1;
int main(void) { return (int)crux_cli_init(NULL, NULL, 0u); }
"""
SOURCE = """
#include <crux/cli_zephyr.h>
static crux_cli_result_t run(crux_cli_call_t *call, size_t argc, const char *const *argv, void *context)
{
    (void)call; (void)argc; (void)argv; (void)context;
    return CRUX_CLI_OK;
}
"""


def load_check():
    """The check as a module."""
    spec = importlib.util.spec_from_file_location("check_cli_commands", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module  # its dataclasses look their module up
    spec.loader.exec_module(module)
    return module


def command(name, access="CRUX_CLI_SESSION_ONLY", low=0, high=0, flags="CRUX_CLI_CHANNEL_SERIAL",
            handler="run", summary="a test command"):
    return (f'CRUX_CLI_COMMAND("{name}", "{summary}", {access}, {low}, {high}, {flags}, {handler}, NULL)')


def record(module, *commands):
    """A source with one module: its table and its record."""
    entries = ",\n    ".join(commands)
    return (f"{SOURCE}static const crux_cli_command_t {module}_commands[] = {{\n    {entries},\n}};\n"
            f"CRUX_CLI_MODULE({module}, {module}_commands);\n")


def _makes_elf(compiler):
    if shutil.which(compiler) is None:
        return False
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "probe.c"
        source.write_text("int main(void) { return 0; }\n")
        result = subprocess.run([compiler, "-nostartfiles", "-nodefaultlibs", "-Wl,-e,main", str(source), "-o",
                                 str(Path(tmp) / "probe")], capture_output=True, check=False)
        return result.returncode == 0 and (Path(tmp) / "probe").read_bytes()[:4] == b"\x7fELF"


def elf_compiler():
    """A C compiler that links ELF files: CRUX_ELF_CC, or the host's on Linux. None if there is none."""
    chosen = os.environ.get("CRUX_ELF_CC")
    candidates = [chosen] if chosen else [os.environ.get("CC"), "cc", "gcc", "clang"]
    return next((name for name in candidates if name and _makes_elf(name)), None)


class Project:
    """One build folder. Sources belong to libraries; image() links them and writes what the check reads."""

    def __init__(self, root, compiler, flags=("-g",), link=(), main=MAIN):
        self.root = Path(root).resolve()
        self.crux = self.root / "crux"
        self.product = self.root / "product"
        self.build = self.root / "build"
        self.compiler = compiler
        # A cross compiler <prefix>gcc has its other tools beside it.
        self.prefix = compiler.removesuffix("gcc") if compiler.endswith("-gcc") else ""
        self.flags = list(flags)
        self.link = list(link)
        self.libraries = {}
        self.entries = []
        for folder in (self.crux / "components/cli", self.crux / "framework", self.product, self.build):
            folder.mkdir(parents=True)
        for name, text in STAND_INS.items():
            path = self.root / "stand_in" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("#pragma once\n" + text)
        (self.root / "main.c").write_text(main)
        (self.root / "section.ld").write_text(SECTION)
        for source in (*CORE, self.root / "main.c"):
            self.compile("core", source)

    def compile(self, library, source, flags=(), listed=True):
        """Compile one source of a library, as an entry of compile_commands.json."""
        name = f"{library}.dir/{Path(source).name}.obj"
        output = self.build / name
        output.parent.mkdir(parents=True, exist_ok=True)
        includes = [argument for path in (self.root / "stand_in", *INCLUDES) for argument in ("-I", str(path))]
        arguments = [self.compiler, "-std=gnu17", "-Os", "-ffunction-sections", "-fdata-sections",
                     "-DCRUX_CLI_LINE_MAX=320", "-DCRUX_CLI_TOKENS_MAX=10", *self.flags, *flags, *includes,
                     "-o", name, "-c", str(source)]
        subprocess.run(arguments, cwd=self.build, check=True)
        self.libraries.setdefault(library, []).append(name)
        if listed:
            self.entries.append({"directory": str(self.build), "command": " ".join(arguments),
                                 "file": str(source), "output": name})
        return output

    def module(self, library, folder, module, *commands, flags=(), listed=True):
        source = folder / f"{module}_record.c"
        source.write_text(record(module, *commands))
        return self.compile(library, source, flags, listed)

    def archive(self, library):
        name = f"lib{library}.a"
        (self.build / name).unlink(missing_ok=True)
        subprocess.run([self.prefix + "ar", "qc", name, *self.libraries[library]], cwd=self.build, check=True)
        return name

    def image(self, whole=(), plain=(), unlinked=(), script=True, native=False):
        """Link the image. unlinked libraries are archived and left out of the link. native links as native_sim
        does: a relocatable file with the map, its symbols _* made local, and the executable from that
        (scripts/native_simulator/Makefile of Zephyr)."""
        for library in unlinked:
            self.archive(library)
        start = [self.compiler, *self.flags, *self.link, "-nostartfiles", "-nodefaultlibs", "-Wl,-e,main"]
        final = ["-Wl,--gc-sections", "-Wl,--unresolved-symbols=ignore-all"]
        command_line = [*start, *(["-r"] if native else final), "-Wl,-Map=zephyr.map",
                        "-Wl,--whole-archive", *[self.archive(name) for name in ("core", *whole)],
                        "-Wl,--no-whole-archive", *[self.archive(name) for name in plain],
                        *(["-T", str(self.root / "section.ld")] if script else
                          ["-Wl,--defsym=_crux_cli_module_list_start=0,--defsym=_crux_cli_module_list_end=0"]),
                        "-o", "zephyr.elf"]
        self._run(command_line)
        if native:
            self._run([self.prefix + "objcopy", "-w", "--localize-symbol=_*", "zephyr.elf", "local.o"])
            self._run([*start, "-no-pie", *final, "-Wl,--whole-archive", "local.o", "-o", "zephyr.elf"])
        (self.build / "compile_commands.json").write_text(json.dumps(self.entries))
        return self.build / "zephyr.elf"

    def _run(self, arguments):
        result = subprocess.run(arguments, cwd=self.build, capture_output=True, text=True, check=False)
        if result.returncode != 0:
            raise AssertionError(result.stderr)

    def strip(self, option):
        self._run([self.prefix + "strip", option, "zephyr.elf"])

    def arguments(self, *extra):
        return ["--elf", str(self.build / "zephyr.elf"), "--map", str(self.build / "zephyr.map"),
                "--compile-commands", str(self.build / "compile_commands.json"), "--crux-root", str(self.crux),
                "--tokens-max", "10", "--output", str(self.build / "crux_cli_commands.tsv"), *extra]
