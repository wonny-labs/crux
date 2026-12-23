# SPDX-License-Identifier: Apache-2.0
"""scripts/framework/check_update_callers.py: product code of a framework image never calls the update agent.

The tests compile small sources to ELF objects and write the compile database that a build would. The
objects are only read, so a compiler that makes x86-64 ELF objects is enough: the host's on Linux, and
Apple's clang with a Linux target. The link maps hold only the lines that the check reads; the CI check
update-image-native-sim reads the map of a real link.
"""

import importlib.util
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "scripts/framework/check_update_callers.py"
HOOK = ROOT / "framework/cmake/update_callers.cmake"
ARCHIVES = ROOT / "scripts/check-cli-commands.py"  # the script takes its reader of libraries
CC = shutil.which("cc")
COMPILER = [CC, "-target", "x86_64-unknown-linux-gnu"] if sys.platform == "darwin" else [CC]
HAS_OBJECTS = CC is not None and importlib.util.find_spec("elftools") is not None

AGENT = """
extern int crux_update_confirm(void), crux_update_begin(const void *), crux_image_confirm(void);
extern int crux_image_request_test(int), crux_update_counter_provision(void), crux_image_slot_get(int);
"""


def declared(header):
    """The functions that a public header declares."""
    text = re.sub(r"/\*.*?\*/", " ", (ROOT / header).read_text(), flags=re.DOTALL)
    return set(re.findall(r"\b(crux_(?:update|image)_\w+)\s*\(", text))


def library(path, *objects, thin=False):
    """A library as GNU ar writes it. A thin one holds the names of its objects only."""
    names = b"".join(f"{one.name}/\n".encode() for one in objects)
    parts = [b"!<thin>\n" if thin else b"!<arch>\n", b"%-48s%-10d`\n" % (b"//", len(names)), names]
    parts.append(b"\n" * (len(names) % 2))
    offset = 0
    for one in objects:
        data = one.read_bytes()
        parts.append(b"%-48s%-10d`\n" % (f"/{offset}".encode(), len(data)))
        parts.append(b"" if thin else data + b"\n" * (len(data) % 2))
        offset += len(one.name) + 2
    path.write_bytes(b"".join(parts))


class Build:
    """A Crux tree, a product tree and a build folder with a compile database and the map of a link."""

    def __init__(self, folder):
        self.root = pathlib.Path(folder).resolve()
        self.crux, self.product, self.build = (self.root / name for name in ("crux", "product", "build"))
        for path in (self.crux / "components/agent", self.crux / "framework/src", self.crux / "tests",
                     self.product, self.build):
            path.mkdir(parents=True)
        self.entries = []
        self.loaded = ["linker stubs"]
        self.objects = 0
        self.add(self.crux / "framework/src/start.c", "int start(void) { return crux_update_confirm(); }")

    def add(self, path, body, flags=(), compiled=True, output_key=True,
            listed=True, loaded=True):
        path.write_text(AGENT + body + "\n")
        name = f"{path.stem}{self.objects}.obj"
        self.objects += 1
        command = [*COMPILER, "-g", "-O2", "-ffreestanding", *flags, "-o", name, "-c", str(path)]
        if compiled:
            subprocess.run(command, cwd=self.build, check=True)
        entry = {"directory": str(self.build), "command": " ".join(command), "file": str(path)}
        if output_key:
            entry["output"] = name
        if listed:
            self.entries.append(entry)
        if compiled and loaded:
            self.loaded.append(name)
        return self.build / name

    def check(self, crux=None):
        database = self.build / "compile_commands.json"
        database.write_text(json.dumps(self.entries))
        link_map = self.build / "zephyr/zephyr.map"
        link_map.parent.mkdir(exist_ok=True)
        link_map.write_text("".join(f"LOAD {name}\n" for name in self.loaded))
        done = subprocess.run([sys.executable, str(SCRIPT), "--compile-commands", str(database),
                               "--map", str(link_map),
                               "--crux-root", str(crux or self.crux)], capture_output=True, text=True, check=False)
        return done.returncode, done.stdout + done.stderr


@unittest.skipUnless(HAS_OBJECTS, "needs pyelftools and a C compiler that makes ELF objects")
class Callers(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.build = Build(folder.name)

    def assertRefused(self, *texts):
        code, output = self.build.check()
        self.assertEqual(1, code, output)
        for text in texts:
            self.assertIn(text, output)
        self.assertNotIn("Traceback", output)
        return output

    def assertPasses(self):
        code, output = self.build.check()
        self.assertEqual(0, code, output)
        return output

    def test_an_image_whose_product_leaves_the_agent_alone_passes(self):
        self.build.add(self.build.product / "main.c", "int main(void) { return 0; }")
        self.assertIn("outside Crux: 1", self.assertPasses())

    def test_a_call_is_refused_with_its_source_and_function(self):
        source = self.build.product / "app.c"
        self.build.add(source, "int stop(void) { return crux_update_begin(0) + crux_image_confirm(); }")
        output = self.assertRefused(str(source), "crux_update_begin()", "crux_image_confirm()")
        self.assertNotIn("start.c", output)

    def test_an_address_is_as_good_as_a_call(self):
        self.build.add(self.build.product / "app.c", "int (*const table[])(int) = { crux_image_request_test };")
        self.assertRefused("crux_image_request_test()")

    def test_the_service_functions_and_the_image_state_query_are_for_a_product(self):
        self.build.add(self.build.product / "app.c",
                       "int serve(void) { return crux_update_counter_provision() + crux_image_slot_get(1); }")
        self.assertPasses()

    def test_a_text_or_a_declaration_is_no_call(self):
        self.build.add(self.build.product / "app.c",
                       'const char *text(void) { return "crux_update_confirm"; }')
        self.assertPasses()

    def test_crux_code_outside_its_components_and_framework_counts_as_product_code(self):
        self.build.add(self.build.crux / "tests/app.c", "int f(void) { return crux_update_confirm(); }")
        self.assertRefused("tests/app.c")

    def test_each_object_of_a_source_counts(self):
        source = self.build.product / "app.c"
        self.build.add(source, "int f(void) { return crux_update_confirm(); }")
        self.build.add(source, "int f(void) { return 0; }")
        self.assertRefused("crux_update_confirm()")

    def test_a_link_into_crux_does_not_hide_a_product_source(self):
        real = self.build.product / "app.c"
        self.build.add(real, "int f(void) { return crux_update_confirm(); }")
        link = self.build.crux / "components/agent/app.c"
        link.symlink_to(real)
        self.build.entries[-1]["file"] = str(link)
        self.assertRefused(str(real))

    def test_a_path_that_only_begins_like_crux_is_a_product(self):
        folder = self.build.root / "crux/components_of_the_product"
        folder.mkdir()
        self.build.add(folder / "app.c", "int f(void) { return crux_update_confirm(); }")
        self.assertRefused("components_of_the_product")

    def test_a_database_without_output_names_is_read_by_the_command(self):
        self.build.add(self.build.product / "app.c", "int f(void) { return crux_update_confirm(); }",
                       output_key=False)
        self.assertRefused("crux_update_confirm()")

    def test_link_time_optimisation_does_not_hide_a_call(self):
        self.build.add(self.build.product / "app.c", "int f(void) { return crux_update_confirm(); }",
                       flags=("-flto",))
        self.assertRefused("crux_update_confirm()")

    def test_an_object_that_this_build_does_not_make_is_left_out(self):
        self.build.add(self.build.product / "app.c", "int f(void) { return crux_update_confirm(); }",
                       compiled=False)
        self.assertPasses()

    def test_a_linked_object_that_the_database_does_not_list_is_read_too(self):
        # A target with EXPORT_COMPILE_COMMANDS off, or an object that another build made.
        self.build.add(self.build.product / "app.c", "int f(void) { return crux_update_confirm(); }",
                       listed=False)
        self.assertRefused("app1.obj", "crux_update_confirm()")

    def test_a_linked_library_that_the_database_does_not_list_is_read_too(self):
        folder = self.build.build / "modules"
        folder.mkdir()
        for thin in (False, True):
            with self.subTest(thin=thin):
                calls = self.build.add(self.build.product / "a_source_with_a_long_name.c",
                                       "int f(void) { return crux_image_confirm(); }", listed=False, loaded=False)
                calls = calls.rename(folder / calls.name)
                quiet = self.build.add(self.build.product / "b.c", "int g(void) { return 0; }", listed=False,
                                       loaded=False).rename(folder / "b.obj")
                library(folder / "libproduct.a", quiet, calls, thin=thin)
                self.build.loaded = [*self.build.loaded[:2], "modules/libproduct.a"]
                self.assertRefused(f"libproduct.a({calls.name})", "crux_image_confirm()")
                library(folder / "libproduct.a", quiet, thin=thin)
                self.assertPasses()

    def test_a_crux_object_is_known_inside_its_library(self):
        crux = self.build.add(self.build.crux / "components/agent/agent.c",
                              "int crux_update_cancel(void) { return crux_update_confirm(); }", loaded=False)
        library(self.build.build / "libcrux.a", crux)
        self.build.loaded.append("libcrux.a")
        self.assertPasses()

    def test_an_unlisted_object_that_holds_the_agent_is_refused(self):
        # Product objects joined with the agent into one object no longer have an open reference.
        self.build.add(self.build.product / "joined.c",
                       "int crux_update_cancel(void) { return 0; } int f(void) { return crux_update_cancel(); }",
                       listed=False)
        self.assertRefused("crux_update_cancel()")

    def test_a_linked_file_that_is_not_there_is_refused(self):
        self.build.loaded.append("libgone.a")
        self.assertRefused("libgone.a")

    def test_the_temporary_objects_of_link_time_optimisation_are_no_input(self):
        self.build.loaded += ["/tmp/ccAbCdEf.ltrans0.ltrans.o", "/tmp/ccAbCdEf.lto.o"]
        self.assertPasses()

    def test_a_map_without_the_files_of_the_link_fails(self):
        # Another linker writes another map, and the check cannot tell what the image holds.
        self.build.loaded = []
        self.assertRefused("zephyr.map")

    def test_a_check_that_sees_nothing_of_crux_fails(self):
        # A wrong root would make every source a product source, or a wrong database none.
        self.build.add(self.build.product / "main.c", "int main(void) { return 0; }")
        code, output = self.build.check(crux=self.build.root / "elsewhere")
        self.assertEqual(1, code)
        self.assertIn("no object of Crux", output)

    def test_an_unreadable_object_or_database_fails(self):
        self.build.add(self.build.product / "app.c", "int f(void) { return 0; }").write_bytes(b"no object")
        self.assertRefused(".obj")
        self.build.entries = "none"
        self.assertRefused("compile_commands.json")


class Functions(unittest.TestCase):
    def test_the_list_is_every_function_of_the_agent_and_the_two_that_change_the_boot(self):
        spec = importlib.util.spec_from_file_location("check_update_callers", SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        agent = declared("components/update_agent/include/crux/update_agent.h")
        self.assertIn("crux_update_reset_prepare", agent)
        state = declared("components/image_state/include/crux/image_state.h")
        boot = {"crux_image_confirm", "crux_image_request_test"}
        self.assertLessEqual(boot, state)
        self.assertEqual(agent | boot, set(module.FUNCTIONS))
        service = declared("components/update_agent/include/crux/update_agent_service.h")
        self.assertEqual(set(), service & set(module.FUNCTIONS))


@unittest.skipUnless(shutil.which("cmake") and shutil.which("ninja") and HAS_OBJECTS, "needs cmake and ninja")
class Hook(unittest.TestCase):
    """framework/cmake/update_callers.cmake in a small project, for both kinds of image."""

    PROJECT = """cmake_minimum_required(VERSION 3.20)
project(image C)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(ZEPHYR_BINARY_DIR "${{CMAKE_BINARY_DIR}}/zephyr")
set(KERNEL_MAP_NAME zephyr.map)
set(PYTHON_EXECUTABLE "{python}")
set(CONFIG_BUILD_OUTPUT_EXE {exe})
include("{hook}")
add_library(crux_part OBJECT "{crux}/components/part.c")
add_library(app OBJECT app.c)
set_target_properties(app PROPERTIES EXPORT_COMPILE_COMMANDS {listed})
file(GENERATE OUTPUT zephyr/zephyr.map
     CONTENT "LOAD $<JOIN:$<TARGET_OBJECTS:crux_part>;$<TARGET_OBJECTS:app>,\nLOAD >\n")
add_custom_target(native_runner_executable)
add_dependencies(native_runner_executable crux_part app)
get_property(steps GLOBAL PROPERTY extra_post_build_commands)
add_custom_target(final ALL ${{steps}} VERBATIM)
add_dependencies(final crux_part app)
"""

    def build(self, exe, body, listed=True):
        with tempfile.TemporaryDirectory() as folder:
            root = pathlib.Path(folder).resolve()
            crux = root / "crux"
            for path in ("components", "framework/cmake", "scripts/framework"):
                (crux / path).mkdir(parents=True)
            (crux / "components/part.c").write_text("int part(void) { return 0; }\n")
            for path in (HOOK, SCRIPT, ARCHIVES):
                shutil.copy(path, crux / path.relative_to(ROOT))
            (root / "app.c").write_text(AGENT + body)
            (root / "CMakeLists.txt").write_text(self.PROJECT.format(
                python=sys.executable, exe="y" if exe else "", crux=crux, listed="ON" if listed else "OFF",
                hook=crux / HOOK.relative_to(ROOT)))
            target = " ".join(COMPILER[1:])
            subprocess.run(["cmake", "-G", "Ninja", "-S", folder, "-B", f"{folder}/build",
                            "-DCMAKE_C_COMPILER_WORKS=1", f"-DCMAKE_C_FLAGS={target} -ffreestanding"],
                           check=True, capture_output=True, text=True)
            done = subprocess.run(["cmake", "--build", f"{folder}/build"], capture_output=True, text=True,
                                  check=False)
        return done.returncode, done.stdout + done.stderr

    def test_the_build_stops_at_a_product_that_calls_the_agent(self):
        for exe in (True, False):
            with self.subTest(native=exe):
                code, output = self.build(exe, "int f(void) { return crux_update_confirm(); }\n")
                self.assertNotEqual(0, code, output)
                self.assertIn("crux_update_confirm()", output)
                code, output = self.build(exe, "int f(void) { return 0; }\n")
                self.assertEqual(0, code, output)
                self.assertIn("outside Crux: 1", output)

    def test_the_build_stops_at_a_caller_whose_target_leaves_the_compile_database(self):
        for exe in (True, False):
            with self.subTest(native=exe):
                code, output = self.build(exe, "int f(void) { return crux_update_confirm(); }\n", listed=False)
                self.assertNotEqual(0, code, output)
                self.assertIn("app.c", output)
                self.assertIn("crux_update_confirm()", output)

    def test_every_framework_image_with_the_agent_has_the_check(self):
        text = re.sub(r"#[^\n]*", "", (ROOT / "framework/CMakeLists.txt").read_text())
        line = 'include("${crux_framework_root}/framework/cmake/update_callers.cmake")'
        self.assertEqual(1, text.count(line))
        block = text[text.rindex("if(", 0, text.index(line)):text.index(line)]
        self.assertEqual("if(CONFIG_CRUX_UPDATE_AGENT)", block.strip())


if __name__ == "__main__":
    unittest.main()
