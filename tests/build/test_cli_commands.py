# SPDX-License-Identifier: Apache-2.0
"""scripts/check-cli-commands.py: the build's list of commands and the images that it refuses.

The rules run on plain data here, so they need no tool. The shared cases of tests/cli/command_vectors.txt hold
them to the registry, which the Host suite tests/cli/vectors.c runs on the same file. The reader runs on a saved
image and on images that this test links, which need pyelftools and a compiler that links ELF files
(CRUX_ELF_CC, or the host's on Linux). CRUX_REQUIRE_CLI_IMAGES=1 makes a missing tool a failure, not a skip.
"""
import base64
import contextlib
import importlib.util
import io
import lzma
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cli_commands_support as support  # noqa: E402

ROOT = support.ROOT
VECTORS = ROOT / "tests/cli/command_vectors.txt"
FIXTURE = ROOT / "tests/build/fixtures/cli_commands"
PORT_CMAKE = ROOT / "components/cli/ports/zephyr/CMakeLists.txt"
COMMANDS_CMAKE = ROOT / "components/cli/ports/zephyr/cli_commands.cmake"
REQUIRED = os.environ.get("CRUX_REQUIRE_CLI_IMAGES") == "1"
HAS_ELFTOOLS = importlib.util.find_spec("elftools") is not None
COMPILER = support.elf_compiler()

check = support.load_check()

BOTH = "CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH"
SERIAL = "CRUX_CLI_CHANNEL_SERIAL"
READ = 'CRUX_CLI_PERMISSION("app.read")'
WRITE = 'CRUX_CLI_PERMISSION("app.write")'
PRODUCT_RULES = ("--application-permission", "app.read", "--application-permission", "app.write")


def builtin_names():
    """The built-in commands that the source declares, in its order. An image here has the default token limit,
    with which every one of them is compiled."""
    source = (ROOT / "components/cli/src/cli_commands.c").read_text(encoding="utf-8")
    table = re.search(r"^const crux_cli_command_t crux_cli_builtin_commands\[\] = \{$(.*?)^\};$", source, re.M | re.S).group(1)
    names = re.findall(r'^ +CRUX_CLI_COMMAND\("([^"]+)",', table, re.M)
    if "help" not in names or len(names) != table.count("CRUX_CLI_COMMAND(") or re.search(r"^ *\{", table, re.M):
        raise AssertionError("cannot read the built-in table of cli_commands.c")
    return names


BUILTINS = builtin_names()


def make(name="cmd", summary="s", access=1, permission=None, low=0, high=0, flags=3, handler=True):
    return check.Command(name=name, summary=summary, access=access, permission=permission, min_args=low,
                         max_args=high, flags=flags, has_handler=handler)


def builtins():
    return check.Module(None, [make(name) for name in BUILTINS])


def run_main(arguments):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        status = check.main(arguments)
    return status, out.getvalue(), err.getvalue()


class SharedCases(unittest.TestCase):
    @staticmethod
    def text(field):
        if field == "(null)":
            return None
        if field == "(empty)":
            return ""
        return re.sub(r"\\x([0-9A-F]{2})", lambda match: chr(int(match.group(1), 16)), field)

    def cases(self):
        found = []
        for line in VECTORS.read_text(encoding="utf-8").splitlines():
            if not line or line.startswith("#"):
                continue
            kind, *fields = line.split("\t")
            if kind == "case":
                found.append((fields[0], None if fields[1] == "accept" else int(fields[2]), []))
                continue
            table, name, summary, access, permission, low, high, flags, handler = fields
            tables = found[-1][2]
            while len(tables) <= int(table):
                tables.append(check.Module(f"table{len(tables)}", []))
            tables[int(table)].commands.append(
                make(self.text(name), self.text(summary), int(access), self.text(permission), int(low),
                     int(high), int(flags), handler == "1"))
        return found

    def test_the_rules_agree_with_the_registry_on_every_shared_case(self):
        cases = self.cases()
        self.assertGreaterEqual(len(cases), 60)
        for name, failed, tables in cases:
            with self.subTest(case=name):
                problems = check.table_problems(builtins(), tables, 10)
                self.assertEqual(problems[0][0] if problems else None, failed, problems)

    def test_the_built_in_commands_pass_the_same_rules(self):
        wrong = check.Module(None, [make("help"), make("help sub"), make("Logout"), make("quit", handler=False)])
        problems = [message for _, message in check.table_problems(wrong, [], 10)]
        self.assertEqual(len(problems), 3, problems)
        self.assertRegex(problems[0], "^the built-in command 'help sub' clashes with the built-in command 'help'")
        self.assertRegex(problems[1], "^the built-in command 'Logout' needs a name")
        self.assertRegex(problems[2], "^the built-in command 'quit' has no handler")

    def test_the_constants_are_those_of_the_headers(self):
        cli = (ROOT / "components/cli/include/crux/cli.h").read_text(encoding="utf-8")
        access = (ROOT / "components/access/include/crux/access.h").read_text(encoding="utf-8")
        zephyr = (ROOT / "components/cli/ports/zephyr/include/crux/cli_zephyr.h").read_text(encoding="utf-8")
        for name, value in (("CHANNEL_SERIAL", check.CHANNEL_SERIAL), ("CHANNEL_SSH", check.CHANNEL_SSH),
                            ("FLAG_INTERACTIVE", check.FLAG_INTERACTIVE),
                            ("FLAG_FORCED_CHANGE_OK", check.FLAG_FORCED_CHANGE_OK)):
            shift = re.search(rf"CRUX_CLI_{name} = 1u << (\d)", cli).group(1)
            self.assertEqual(1 << int(shift), value, name)
        self.assertIn(f"CRUX_CLI_ACCESS_SESSION = {check.ACCESS_SESSION},", cli)
        self.assertIn(f"CRUX_CLI_ACCESS_PERMISSION = {check.ACCESS_PERMISSION}\n", cli)
        self.assertIn(f"#define CRUX_ACCESS_PERMISSION_MAX {check.PERMISSION_MAX}u", access)
        self.assertEqual(zephyr.count(f"sizeof(#id) <= {check.ID_MAX + 1},"), 2)


class ModuleRules(unittest.TestCase):
    def test_an_id_has_1_to_24_bytes_of_lower_case_letters_digits_and_underscore(self):
        for good in ("pump", "a", "9", "crux_net_2", "a" * 24):
            self.assertEqual(check.id_problems([check.Module(good, [make()])]), [], good)
        for bad in ("", "Pump", "pump-1", "a" * 25, "p\u00fcmp", "pump\n"):
            self.assertEqual(len(check.id_problems([check.Module(bad, [make()])])), 1, bad)

    def test_a_wrong_id_is_shown_escaped_in_every_message(self):
        module = check.Module("p\n\u00fc", [make("Bad")])
        messages = check.id_problems([module]) + [text for _, text in check.table_problems(builtins(), [module], 10)]
        self.assertEqual(len(messages), 2)
        for message in messages:
            self.assertTrue(message.isascii() and message.isprintable(), message)

    def test_a_permission_that_the_list_cannot_show_is_refused(self):
        # The registry takes any byte in a permission, so this rule is the check's own.
        for good in ("app.read", "~ !"):
            command = make(access=2, permission=good)
            self.assertEqual(check.permission_problems([check.Module("pump", [command])]), [], good)
        for bad in ("app\tread", "app\nread", "app\x1bread", "app\x7f", "\u00e4pp.read"):
            command = make(access=2, permission=bad)
            problems = check.permission_problems([check.Module("pump", [command])])
            self.assertEqual(len(problems), 1, bad)
            self.assertRegex(problems[0], "'cmd' of module pump .*permission.*printable ASCII")
            self.assertTrue(problems[0].isascii() and problems[0].isprintable())
            self.assertEqual(check.table_problems(builtins(), [check.Module("pump", [command])], 10), [])

    def test_a_module_without_commands_is_refused(self):
        self.assertRegex(check.id_problems([check.Module("pump", [])])[0], "pump.*no command")

    def test_the_source_decides_who_may_use_the_reserved_prefix(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            root = base / "crux"
            for folder in ("components/net", "framework/compose", "samples/demo", "build/zephyr"):
                (root / folder).mkdir(parents=True)
            (base / "product/components").mkdir(parents=True)
            (base / "alias").symlink_to(root)
            (base / "product/linked").symlink_to(root / "components/net")

            def problems(module, *sources):
                return check.source_problems([check.Module(module, [make()])], {module: list(sources)}, root)

            for source in (root / "components/net/r.c", root / "framework/compose/r.c",
                           base / "alias/components/net/r.c", base / "product/linked/r.c",
                           root / "samples/../components/net/r.c"):
                self.assertEqual(problems("crux_net", source), [], source)
                self.assertRegex(problems("net", source)[0], "net.*must start with crux_", source)
            for source in (root / "samples/demo/r.c", root / "build/zephyr/r.c", base / "product/r.c",
                           base / "product/components/r.c", root / "components/../../product/r.c",
                           base / "crux-product/components/r.c"):
                self.assertRegex(problems("crux_net", source)[0], "crux_net.*reserved", source)
                self.assertEqual(problems("net", source), [], source)
            # No known source: a product cannot get the prefix by hiding where the record comes from.
            self.assertRegex(problems("crux_net")[0], "crux_net.*reserved")
            self.assertEqual(problems("net"), [])
            # Two sources can define one id, in two variants of a library. Each one counts.
            self.assertEqual(len(problems("crux_net", root / "framework/r.c", base / "product/r.c")), 1)

    def test_the_application_rules_name_the_command_and_the_option(self):
        permissions = ("app.read", "app.write")

        def problems(command, module="pump", ssh=True, refused_by=None):
            return check.application_problems([check.Module(module, [command])], permissions, ssh, refused_by)

        self.assertEqual(problems(make("pump show", access=2, permission="app.read")), [])
        self.assertEqual(problems(make("pump start", access=2, permission="app.write")), [])
        self.assertRegex(problems(make("pump show"))[0], "pump show.*app.read or app.write")
        self.assertRegex(problems(make("pump show", access=2, permission="access.manage"))[0],
                         "pump show.*app.read or app.write")
        self.assertRegex(problems(make("pump show", access=2, permission="app.read", flags=11))[0],
                         "pump show.*forced password change")
        ssh_command = make("pump show", access=2, permission="app.read", flags=3)
        option = "CONFIG_SOME_OPTION"
        self.assertRegex(problems(ssh_command, refused_by=option)[0], f"pump show.*SSH.*{option}")
        self.assertEqual(problems(ssh_command, ssh=False, refused_by=option), [])
        serial = make("pump show", access=2, permission="app.read", flags=1)
        self.assertEqual(problems(serial, refused_by=option), [])
        # A Crux module follows the rules of its own review.
        self.assertEqual(problems(make("status"), module="crux_framework", refused_by=option), [])
        # Without the list of permissions, the composition has set no such rule.
        self.assertEqual(check.application_problems([check.Module("pump", [make("x")])], (), True, None), [])

    def test_every_problem_names_its_command_and_module(self):
        tables = [check.Module("one", [make("a")]), check.Module("two", [make("a"), make("b", handler=False)])]
        problems = check.table_problems(builtins(), tables, 10)
        self.assertEqual([index for index, _ in problems], [1, 1])
        self.assertRegex(problems[0][1], "'a' of module two .*'a' of module one")
        self.assertRegex(problems[1][1], "'b' of module two .*handler")
        self.assertRegex(check.table_problems(builtins(), [check.Module("one", [make("help me")])], 10)[0][1],
                         "'help me' of module one .*built-in command 'help'")
        # A name that would break the build log is shown escaped.
        text = check.table_problems(builtins(), [check.Module("one", [make("a\x1b\n")])], 10)[0][1]
        self.assertNotRegex(text, "[\x1b\n]")


class CommandList(unittest.TestCase):
    MODULES = [
        ("zebra", [make("zebra", flags=1)]),
        ("crux_web", [make("web show", access=2, permission="web.read", low=1, high=2)]),
        ("alpha", [make("b", flags=5), make("a", flags=15), make("c", flags=2)]),
        ("crux_net", [make("net", flags=9)]),
    ]

    def render(self, ssh):
        modules = [check.Module(name, commands) for name, commands in self.MODULES]
        return check.render(builtins(), modules, ssh)

    def test_the_built_ins_come_first_then_crux_then_the_application_each_by_id(self):
        lines = self.render(True).split("\n")
        self.assertEqual(lines[0], "module\tcommand\taccess\tpermission\tchannels\tflags\tmin_args\tmax_args")
        self.assertEqual(lines[1:], [
            *(f"-\t{name}\tsession\t-\tserial,ssh\t-\t0\t0" for name in BUILTINS),
            "crux_net\tnet\tsession\t-\tserial\tforced-change-ok\t0\t0",
            "crux_web\tweb show\tpermission\tweb.read\tserial,ssh\t-\t1\t2",
            "alpha\tb\tsession\t-\tserial\tinteractive\t0\t0",
            "alpha\ta\tsession\t-\tserial,ssh\tinteractive,forced-change-ok\t0\t0",
            "alpha\tc\tsession\t-\tssh\t-\t0\t0",
            "zebra\tzebra\tsession\t-\tserial\t-\t0\t0",
            "",
        ])

    def test_an_image_without_ssh_lists_only_the_channel_it_has(self):
        channels = {line.split("\t")[1]: line.split("\t")[4] for line in self.render(False).splitlines()[1:]}
        self.assertEqual(channels["help"], "serial")
        self.assertEqual(channels["web show"], "serial")
        # The command is in the image, and no channel reaches it.
        self.assertEqual(channels["c"], "-")


class FakeEntry:
    """As much of a debug information entry of pyelftools as the layout reads."""

    def __init__(self, tag, members=(), **attributes):
        self.tag = "DW_TAG_" + tag
        self.members = members
        self.target = None
        self.attributes = {f"DW_AT_{name}": types.SimpleNamespace(value=value) for name, value in attributes.items()}

    def to(self, target):
        self.target = target
        self.attributes["DW_AT_type"] = types.SimpleNamespace(value=0)
        return self

    def get_DIE_from_attribute(self, _name):
        return self.target

    def iter_children(self):
        return iter(self.members)


class LayoutRules(unittest.TestCase):
    @staticmethod
    def layout(structure):
        return check._Layout(FakeEntry("typedef", name=b"t").to(structure), pointers=("id",), integers=("count",))

    @staticmethod
    def structure(count_type=None, size=8, location=4):
        pointer = FakeEntry("pointer_type")  # no size: the check does not need it
        count = FakeEntry("typedef", name=b"size_t").to(count_type or FakeEntry("base_type", byte_size=4))
        return FakeEntry("structure_type", byte_size=size, members=(
            FakeEntry("member", name=b"id", data_member_location=0).to(pointer),
            FakeEntry("member", name=b"count", data_member_location=location).to(count)))

    def test_only_the_integers_need_a_size(self):
        layout = self.layout(self.structure())
        self.assertEqual((layout.size, layout.offsets, layout.sizes), (8, {"id": 0, "count": 4}, {"count": 4}))

    def test_a_layout_that_cannot_be_right_is_refused(self):
        loop = FakeEntry("typedef", name=b"loop")
        loop.to(loop)
        cases = {
            "a type that names itself": self.structure(count_type=loop),
            "a structure without a size": self.structure(size=0),
            "a member behind the end": self.structure(size=6),
            "a location that is an expression": self.structure(location=[35, 4]),
            "an integer of 16 bytes": self.structure(count_type=FakeEntry("base_type", byte_size=16), size=32),
            "a member without a type": FakeEntry("structure_type", byte_size=8, members=(
                FakeEntry("member", name=b"id", data_member_location=0),
                FakeEntry("member", name=b"count", data_member_location=4))),
            "a missing member": FakeEntry("structure_type", byte_size=8),
            "a typedef that names itself": loop,
        }
        for name, structure in cases.items():
            with self.subTest(name), self.assertRaisesRegex(check.CheckError, "debug information"):
                self.layout(structure)


@unittest.skipUnless(HAS_ELFTOOLS or REQUIRED, "needs pyelftools")
class SavedImage(unittest.TestCase):
    """The image that fixtures/cli_commands/make_image.py linked for Arm."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "zephyr.elf"
        self.data = bytearray(lzma.decompress(base64.b64decode((FIXTURE / "image.elf.xz.b64").read_text())))
        self.path.write_bytes(self.data)

    def section(self, name):
        from elftools.elf.elffile import ELFFile

        section = ELFFile(io.BytesIO(bytes(self.data))).get_section_by_name(name)
        return section["sh_offset"], section["sh_size"], section

    def refused(self, pattern):
        self.path.write_bytes(self.data)
        with self.assertRaisesRegex(check.CheckError, pattern):
            check.read_image(self.path)

    def test_a_built_in_table_of_no_whole_number_of_commands_is_refused(self):
        offset, _, table = self.section(".symtab")
        index = next(i for i, symbol in enumerate(table.iter_symbols()) if symbol.name == check.BUILTINS_SYMBOL)
        size_at = offset + index * table["sh_entsize"] + 8
        size = int.from_bytes(self.data[size_at:size_at + 4], "little")
        for wrong in (size + 1, size - 1, 0):
            with self.subTest(size=wrong):
                self.data[size_at:size_at + 4] = wrong.to_bytes(4, "little")
                self.refused("built-in commands")
        self.data[size_at:size_at + 4] = (size * 1000).to_bytes(4, "little")
        self.refused("0x")

    def test_damaged_debug_information_and_a_cut_file_give_a_message(self):
        good = bytes(self.data)
        for name in (".debug_info", ".debug_abbrev", ".debug_str"):
            offset, size, _ = self.section(name)
            for fill in (b"\0", b"\xff", b"\x81"):
                with self.subTest(section=name, fill=fill):
                    self.data = bytearray(good)
                    self.data[offset:offset + size] = fill * size
                    self.refused("zephyr.elf")
            self.data = bytearray(good)
        for length in (0, 3, 40, len(good) // 2, len(good) - 100):
            with self.subTest(length=length):
                self.data = bytearray(good[:length])
                self.refused("zephyr.elf")

    def test_a_missing_or_wrong_file_of_the_build_gives_a_message(self):
        folder = self.path.parent
        build_map, commands = folder / "zephyr.map", folder / "compile_commands.json"
        arguments = ["--elf", str(self.path), "--map", str(build_map), "--compile-commands", str(commands),
                     "--crux-root", str(folder), "--tokens-max", "10", "--output", str(folder / "list.tsv")]

        def refused(name):
            status, out, err = run_main(arguments)
            self.assertEqual((status, out), (1, ""))
            self.assertRegex(err, f"^check-cli-commands: .*{name}")

        commands.write_text("[]")
        refused("zephyr.map")
        build_map.write_text("LOAD libbad.a\n")
        (folder / "libbad.a").write_bytes(b"!<arch>\n" + b"crux_cli_module_x".ljust(48) + b"size".ljust(10) + b"`\n")
        refused("libbad.a")
        build_map.write_text("LOAD x.o\n")
        for text in ("", "{", "{}", "[1]", "[{}]", '[{"directory": 1, "file": 2, "command": 3}]',
                     '[{"directory": "/", "file": "a.c", "command": "cc \'"}]'):
            with self.subTest(json=text):
                commands.write_text(text)
                refused("compile_commands.json")
        commands.unlink()
        refused("compile_commands.json")

    def test_the_list_of_the_saved_image_matches_byte_for_byte(self):
        image = check.read_image(self.path)
        self.assertEqual([module.id for module in image.modules], ["crux_sample", "pump"])
        self.assertEqual(check.table_problems(image.builtins, image.modules, 10), [])
        self.assertEqual(check.render(image.builtins, image.modules, True).encode("ascii"),
                         (FIXTURE / "crux_cli_commands.tsv").read_bytes())


@unittest.skipUnless((HAS_ELFTOOLS and COMPILER) or REQUIRED, "needs pyelftools and a compiler that links ELF files")
class LinkedImages(unittest.TestCase):
    def setUp(self):
        self.assertTrue(HAS_ELFTOOLS and COMPILER, "CRUX_REQUIRE_CLI_IMAGES=1 needs pyelftools and an ELF compiler")
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def project(self, **options):
        return support.Project(self.folder / f"p{len(list(self.folder.iterdir()))}", COMPILER, **options)

    def pump(self, project, *commands, library="pump", flags=(), **options):
        return project.module(library, project.product, "pump",
                              *(commands or (support.command("pump show", READ),)), flags=flags, **options)

    def refused(self, project, pattern, *extra):
        output = project.build / "crux_cli_commands.tsv"
        output.write_text("stale\n")
        status, out, err = run_main(project.arguments(*extra))
        self.assertEqual(status, 1, out + err)
        self.assertRegex(err, pattern)
        self.assertEqual(out, "")
        self.assertFalse(output.exists(), "a refused image must leave no list")

    def accepted(self, project, *extra):
        status, out, err = run_main(project.arguments(*extra))
        self.assertEqual((status, err), (0, ""), err)
        text = (project.build / "crux_cli_commands.tsv").read_bytes()
        self.assertIn(text.decode("ascii"), out)
        return [line.split("\t")[:2] for line in text.decode("ascii").splitlines()[1:]]

    def symbols(self, project):
        from elftools.elf.elffile import ELFFile

        with open(project.build / "zephyr.elf", "rb") as stream:
            return {symbol.name for symbol in ELFFile(stream).get_section_by_name(".symtab").iter_symbols()}

    def test_a_good_image_is_listed_in_the_log_and_in_the_file(self):
        project = self.project()
        self.pump(project, support.command("pump show", READ, 1, 1), support.command("pump start", WRITE))
        project.module("net", project.crux / "components/cli", "crux_net", support.command("network show", flags=BOTH))
        project.image(whole=["pump", "net"])
        listed = self.accepted(project, "--ssh", *PRODUCT_RULES)
        self.assertEqual(listed, [["-", name] for name in BUILTINS] +
                         [["crux_net", "network show"], ["pump", "pump show"], ["pump", "pump start"]])

    def test_an_image_without_a_record_lists_the_built_in_commands(self):
        project = self.project()
        project.image()
        self.assertEqual(self.accepted(project), [["-", name] for name in BUILTINS])

    def test_an_image_that_never_reads_the_records_lists_the_built_in_commands(self):
        # No code of cli_modules.c is left. On Arm its debug information goes with it.
        project = self.project(main=support.MAIN_WITHOUT_RECORDS)
        project.image()
        self.assertNotIn("crux_cli_zephyr_modules", self.symbols(project))
        self.assertEqual(self.accepted(project), [["-", name] for name in BUILTINS])

    def test_a_record_that_no_code_reads_is_listed(self):
        project = self.project(main=support.MAIN_WITHOUT_RECORDS)
        self.pump(project)
        project.image(whole=["pump"])
        self.assertIn(["pump", "pump show"], self.accepted(project))

    def test_a_native_image_without_a_record_lists_the_built_in_commands(self):
        # The final link drops the empty section with its two symbols, which are local by then.
        project = self.project(main=support.MAIN_WITHOUT_RECORDS)
        project.image(native=True)
        self.assertFalse({check.LIST_START, check.LIST_END} & self.symbols(project))
        self.assertEqual(self.accepted(project), [["-", name] for name in BUILTINS])

    def test_a_native_image_lists_its_records(self):
        project = self.project()
        self.pump(project)
        project.module("fan", project.product, "fan", support.command("fan show"))
        project.image(whole=["pump", "fan"], native=True)
        self.assertEqual(self.accepted(project), [["-", name] for name in BUILTINS] +
                         [["fan", "fan show"], ["pump", "pump show"]])

    def test_a_lost_record_is_refused_in_an_image_that_has_no_other_record(self):
        for native in (False, True):
            for name, options, extra in (("late", {"unlinked": ["pump"]}, ("--library", "libpump.a")),
                                         ("by reference", {"plain": ["pump"]}, ())):
                with self.subTest(name, native=native):
                    project = self.project(main=support.MAIN_WITHOUT_RECORDS)
                    self.pump(project)
                    project.image(native=native, **options)
                    self.refused(project, "module pump .*pump_record.c.*not in the image", *extra)

    def test_a_record_that_the_final_native_link_drops_is_refused(self):
        project = self.project(main=support.MAIN_WITHOUT_RECORDS)
        self.pump(project)
        project.image(whole=["pump"], native=True)
        self.refused(project, r"module pump .*not in the image.*crux_cli_zephyr_modules\(\)")

    def test_a_record_outside_the_section_of_records_is_refused(self):
        project = self.project(main=support.MAIN_WITHOUT_RECORDS)
        self.pump(project)
        (project.root / "section.ld").write_text("SECTIONS { other : { KEEP(*(._crux_cli_module.static.*)) } } "
                                                 "INSERT AFTER .data;\n")
        project.image(whole=["pump"])
        self.refused(project, "module pump .*not in the image")

    def test_a_stripped_image_is_refused(self):
        for main in (support.MAIN_WITHOUT_RECORDS, "int main(void) { return 0; }\n"):
            for option, pattern in (("-s", "no symbols"), ("-g", "debug information")):
                with self.subTest(option, main=main):
                    project = self.project(main=main)
                    project.image()
                    project.strip(option)
                    self.refused(project, pattern)

    def test_an_argument_file_gives_the_same_result(self):
        project = self.project()
        self.pump(project)
        project.image(whole=["pump"])
        arguments = project.build / "arguments"
        arguments.write_text("\n".join(project.arguments()) + "\n")
        status, out, err = run_main([f"@{arguments}"])
        self.assertEqual((status, err), (0, ""))
        self.assertIn("pump\tpump show\t", out)

    def test_an_invalid_command_and_a_clash_are_refused(self):
        project = self.project()
        self.pump(project, support.command("pump show", handler="NULL"), support.command("Pump"),
                  support.command("pump go", low=3, high=1), support.command("help"))
        project.module("fan", project.product, "fan", support.command("pump go"))
        project.image(whole=["pump", "fan"])
        self.refused(project, r"(?s)(?=.*'pump show' of module pump .*handler)(?=.*'Pump' of module pump)"
                              r"(?=.*'pump go' of module pump .*argument)(?=.*'help' of module pump .*built-in)")

    def test_the_application_rules_and_the_module_count_reach_the_image(self):
        project = self.project()
        self.pump(project, support.command("pump show", READ, flags=BOTH))
        project.module("fan", project.product, "fan", support.command("fan show"))
        project.image(whole=["pump", "fan"])
        self.refused(project, "'fan show' of module fan .*app.read or app.write", *PRODUCT_RULES)
        self.refused(project, "2 modules.*at most 1", "--modules-max", "1")
        self.accepted(project, "--modules-max", "2")
        self.refused(project, "'pump show' of module pump .*SSH.*CONFIG_X", "--ssh", "--application-ssh-refused-by",
                     "CONFIG_X")

    def test_a_reserved_id_outside_crux_and_a_free_id_inside_are_refused(self):
        project = self.project()
        project.module("bad", project.product, "crux_pump", support.command("pump show"))
        project.module("net", project.crux / "framework", "net", support.command("net show"))
        project.image(whole=["bad", "net"])
        self.refused(project, "(?s)(?=.*crux_pump.*reserved)(?=.*net.*must start with crux_)")

    def test_a_reserved_id_from_an_object_that_the_build_does_not_list_is_refused(self):
        project = self.project()
        project.module("bad", project.product, "crux_pump", support.command("pump show"), listed=False)
        project.image(whole=["bad"])
        self.refused(project, "crux_pump.*reserved")

    def test_a_record_lost_from_a_library_that_is_not_linked_whole_is_refused(self):
        project = self.project()
        self.pump(project)
        project.image(plain=["pump"])
        self.refused(project, "(?s)module pump .*pump_record.c.*not in the image.*target_sources")

    def test_a_record_in_a_library_that_was_declared_too_late_is_refused(self):
        # zephyr_library_named() in an application adds the library to ZEPHYR_LIBS after Zephyr has read it, so
        # the archive is not in the link at all. The build passes the declared libraries.
        project = self.project()
        self.pump(project)
        project.image(unlinked=["pump"])
        self.refused(project, "module pump .*not in the image", "--library", str(project.build / "libpump.a"))
        self.refused(project, "module pump .*not in the image", "--library", "libpump.a")

    def test_a_lost_record_with_a_wrong_id_is_refused(self):
        project = self.project()
        project.module("fan", project.product, "Fan", support.command("fan show"))
        project.image(unlinked=["fan"])
        self.refused(project, "module Fan .*Fan_record.c.*not in the image", "--library", "libfan.a")

    def test_a_second_record_with_one_id_is_refused_when_only_one_is_in_the_image(self):
        for name, options, extra in (("late", {"unlinked": ["other"]}, ("--library", "libother.a")),
                                     ("by reference", {"plain": ["other"]}, ())):
            with self.subTest(name):
                project = self.project()
                self.pump(project)
                (project.product / "other").mkdir()
                project.module("other", project.product / "other", "pump", support.command("other show"))
                project.image(whole=["pump"], **options)
                self.refused(project, r"module pump is defined more than once.*product/other/pump_record.c in "
                                      r"libother.a, .*product/pump_record.c in libpump.a", *extra)

    def test_a_library_that_is_named_twice_counts_once(self):
        project = self.project()
        self.pump(project)
        project.image(whole=["pump"])
        self.accepted(project, "--library", str(project.build / "libpump.a"), "--library", "libpump.a")

    def test_a_table_that_ends_outside_its_section_is_refused(self):
        project = self.project()
        source = project.product / "big_record.c"
        source.write_text(support.record("big", support.command("big show")).replace(
            "CRUX_CLI_MODULE(big, big_commands);",
            "const TYPE_SECTION_ITERABLE(crux_cli_module_t, crux_cli_module_big, crux_cli_module, big) = "
            '{"big", big_commands, 0x7fffffff};'))
        project.compile("big", source)
        project.image(whole=["big"])
        self.refused(project, r"module big: the image has no \d{11,} bytes at 0x")

    def test_a_permission_that_the_list_cannot_show_is_refused_in_an_image(self):
        project = self.project()
        self.pump(project, support.command("pump show", 'CRUX_CLI_PERMISSION("app\\tread")'))
        project.image(whole=["pump"])
        self.refused(project, "'pump show' of module pump .*permission.*printable ASCII")

    def test_a_record_that_is_compiled_and_belongs_to_no_library_of_the_image_is_accepted(self):
        project = self.project()
        self.pump(project)
        project.module("fan", project.product, "fan", support.command("fan show"))
        project.image(whole=["fan"], unlinked=["pump"])
        listed = self.accepted(project, "--library", str(project.build / "libfan.a"), "--library",
                               str(project.build / "libnever_built.a"))
        self.assertIn(["fan", "fan show"], listed)
        self.assertNotIn(["pump", "pump show"], listed)

    def test_a_map_without_the_link_inputs_counts_every_object_as_linked(self):
        project = self.project()
        self.pump(project)
        project.image(unlinked=["pump"])
        (project.build / "zephyr.map").write_text("a map of another linker\n")
        self.refused(project, "module pump .*not in the image")

    def test_an_image_without_debug_information_is_refused(self):
        project = self.project(flags=[])
        self.pump(project)
        project.image(whole=["pump"])
        self.refused(project, "debug information")

    def test_an_image_without_the_section_of_records_is_refused(self):
        project = self.project()
        project.image(script=False)
        image = project.build / "zephyr.elf"
        image.write_bytes(image.read_bytes().replace(b"_crux_cli_module_list_start", b"_crux_cli_module_list_xtart"))
        self.refused(project, "_crux_cli_module_list_start")

    def test_an_image_that_never_starts_the_command_line_has_an_empty_list_and_no_record(self):
        main = support.MAIN.replace("return (int)crux_cli_init(&modules->table, &modules->count, count);",
                                    "return modules != NULL;")
        project = self.project(main=main)
        project.image()
        self.assertEqual(self.accepted(project), [])
        self.pump(project)
        project.image(whole=["pump"])
        self.refused(project, "crux_cli_init")

    def test_a_relocatable_file_and_a_file_of_another_kind_are_refused(self):
        project = self.project()
        relocatable = self.pump(project)
        project.image(whole=["pump"])
        (project.build / "zephyr.elf").write_bytes(relocatable.read_bytes())
        self.refused(project, "relocatable")
        (project.build / "zephyr.elf").write_text("not an image")
        self.refused(project, "zephyr.elf")

    def test_a_record_hidden_by_link_time_optimisation_is_refused(self):
        project = self.project()
        self.pump(project, flags=["-flto"])
        project.image(unlinked=["pump"])
        self.refused(project, "pump_record.c.*link-time optimi[sz]ation", "--library", "libpump.a")
        self.pump(project, flags=["-flto"], library="other", listed=False)
        project.entries.pop()
        project.image(unlinked=["other"])
        self.refused(project, r"libother.a\(pump_record.c.obj\).*link-time optimi[sz]ation", "--library", "libother.a")

    def test_link_time_optimisation_of_a_user_of_the_records_is_accepted(self):
        project = self.project()
        project.compile("user", support.CLI / "ports/zephyr/cli_modules.c", flags=["-flto"])
        project.image(unlinked=["user"])
        self.accepted(project, "--library", "libuser.a")

    def test_a_record_hidden_by_link_time_optimisation_is_refused_in_the_link(self):
        project = self.project()
        output = self.pump(project, flags=["-flto"])
        if output.read_bytes().startswith(check.LLVM_BITCODE):
            self.skipTest("the compiler makes LLVM bitcode, which GNU ld does not link")
        project.image(whole=["pump"])
        self.refused(project, "pump_record.c.*link-time optimi[sz]ation")

    def test_a_position_independent_image_is_read_through_its_relocations(self):
        project = self.project(flags=["-g", "-fPIE"], link=["-pie"])
        self.pump(project, support.command("pump show", READ, 1, 2))
        try:
            project.image(whole=["pump"])
        except AssertionError as error:
            self.skipTest(f"the compiler links no position-independent image: {error}")
        self.assertIn(["pump", "pump show"], self.accepted(project))


class BuildWiring(unittest.TestCase):
    port = PORT_CMAKE.read_text(encoding="utf-8")
    text = COMMANDS_CMAKE.read_text(encoding="utf-8") if COMMANDS_CMAKE.is_file() else ""

    def test_the_check_runs_for_every_image_with_the_console(self):
        index = self.port.index('include("${CMAKE_CURRENT_LIST_DIR}/cli_commands.cmake")')
        opening = self.port.rfind("if(CONFIG_CRUX_CLI_CONSOLE)", 0, index)
        self.assertTrue(0 <= opening < index < self.port.find("endif()", opening))

    def test_boards_use_the_post_build_property_and_native_sim_the_final_executable(self):
        code = re.sub(r"#[^\n]*", "", self.text)
        self.assertRegex(code, r"set_property\(GLOBAL APPEND PROPERTY extra_post_build_commands\s+COMMAND")
        self.assertRegex(code, r"set_property\(GLOBAL APPEND PROPERTY extra_post_build_byproducts")
        self.assertRegex(code, r"add_custom_target\(crux_cli_commands ALL")
        self.assertRegex(code, r"add_dependencies\(crux_cli_commands native_runner_executable\)")
        self.assertIn("ZEPHYR_LIBS", code)
        self.assertIn("crux_cli_commands.tsv", code)

    @unittest.skipUnless(REQUIRED or (shutil.which("cmake") and shutil.which("ninja")), "needs CMake and Ninja")
    def test_a_built_tree_checks_again_when_a_late_library_or_an_argument_changes(self):
        """A small project in place of Zephyr. Its Python only notes that the check ran."""
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp).resolve()
            build, log, late = folder / "build", folder / "log", folder / "late.c"
            (folder / "python").write_text(f'#!/bin/sh\necho run >> "{log}"\ncp "${{2#@}}" "{folder}/arguments"\n')
            (folder / "python").chmod(0o755)
            (folder / "main.c").write_text("int main(void) { return 0; }\n")
            late.write_text("int late;\n")
            (folder / "zephyr").mkdir()
            (folder / "zephyr/CMakeLists.txt").write_text(f"""
set(ZEPHYR_BINARY_DIR "${{CMAKE_BINARY_DIR}}")
set(PYTHON_EXECUTABLE "{folder}/python")
set(KERNEL_ELF_NAME zephyr.elf)
set(KERNEL_MAP_NAME zephyr.map)
set(CONFIG_CRUX_CLI_TOKENS_MAX 10)
include("{COMMANDS_CMAKE}")
add_executable(final "{folder}/main.c")
get_property(commands GLOBAL PROPERTY extra_post_build_commands)
get_property(byproducts GLOBAL PROPERTY extra_post_build_byproducts)
add_custom_command(TARGET final POST_BUILD ${{commands}} COMMAND ${{CMAKE_COMMAND}} -E touch ${{byproducts}}
    BYPRODUCTS ${{byproducts}})
set(logical_target_for_zephyr_elf final PARENT_SCOPE)
""")
            (folder / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.20)
project(probe C)
add_subdirectory(zephyr)
if(LATE)
    add_library(late STATIC late.c)
    set_property(GLOBAL APPEND PROPERTY ZEPHYR_LIBS late)
endif()
if(MODULES_MAX)
    set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS --modules-max ${MODULES_MAX})
endif()
""")

            def runs(*options):
                for command in (["cmake", "-GNinja", "-S", str(folder), "-B", str(build), *options],
                                ["cmake", "--build", str(build)]):
                    result = subprocess.run(command, capture_output=True, text=True, check=False)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                return len(log.read_text().splitlines())

            self.assertEqual(runs(), 1)
            self.assertEqual(runs(), 1, "nothing changed")
            self.assertEqual(runs("-DLATE=ON"), 2, "a late library is new")
            self.assertIn("liblate.a", (folder / "arguments").read_text())
            self.assertEqual(runs(), 2, "nothing changed")
            late.write_text("int late;\nint record;\n")
            self.assertEqual(runs(), 3, "a late library has another object")
            self.assertEqual(runs("-DMODULES_MAX=3"), 4, "an argument changed")
            self.assertIn("--modules-max\n3\n", (folder / "arguments").read_text())
            self.assertEqual(runs(), 4, "nothing changed")
            query = subprocess.run(["ninja", "-C", str(build), "-t", "query", "zephyr/final"], capture_output=True, text=True,
                                   check=True).stdout
            self.assertIn("scripts/check-cli-commands.py", query, "a changed script does not run again")

    def test_the_root_comes_from_the_place_of_the_file_and_not_from_a_name(self):
        self.assertRegex(self.text, r'get_filename_component\(\w+ "\$\{CMAKE_CURRENT_LIST_DIR\}/\.\./\.\./\.\./\.\."')


if __name__ == "__main__":
    unittest.main()
