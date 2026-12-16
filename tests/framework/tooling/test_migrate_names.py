# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/migrate_names.py, the table-driven framework rename (name map)."""

from __future__ import annotations

import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
SCRIPT = REPO / "scripts" / "framework" / "migrate_names.py"
MAP = REPO / "scripts" / "framework" / "rename-map.tsv"
FIXTURES = HERE / "fixtures" / "migrate_names"


def load_module():
    spec = importlib.util.spec_from_file_location("migrate_names", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    sys.modules["migrate_names"] = module
    spec.loader.exec_module(module)
    return module


mn = load_module()
RMAP = mn.load_map(MAP)


def rewrite(text, path="src/x.c"):
    return mn.rewrite_text(text, path, RMAP)


def write_tree(root: Path, files: dict[str, str]) -> None:
    for rel, text in files.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)


def read_tree(root: Path) -> dict[str, str]:
    return {
        str(p.relative_to(root)): p.read_text()
        for p in sorted(root.rglob("*"))
        if p.is_file() and ".git" not in p.parts
    }


class MapContent(unittest.TestCase):
    def test_all_43_kconfig_symbols_in_both_forms(self):
        pairs = {(r.old, r.new) for r in RMAP.rows if r.kind == "kconfig"}
        self.assertEqual(len(pairs), 86)
        self.assertIn(("CONFIG_CRUX_FWK", "CONFIG_CRUX_FRAMEWORK"), pairs)
        self.assertIn(("CRUX_FWK", "CRUX_FRAMEWORK"), pairs)
        self.assertIn(
            ("CRUX_FWK_WATCHDOG_TIMEOUT_MS", "CRUX_FRAMEWORK_WATCHDOG_TIMEOUT_MS"), pairs
        )

    def test_195_internal_names_take_the_framework_area_word(self):
        internal = {r.old: r.new for r in RMAP.rows if r.kind == "internal"}
        self.assertEqual(len(internal), 195)
        self.assertEqual(RMAP.keep, set())
        self.assertEqual(internal["crux_fwk_app_port_call"], "crux_framework_app_port_call")
        self.assertEqual(internal["CRUX_FWK_TEST_BOOT"], "CRUX_FRAMEWORK_TEST_BOOT")
        self.assertEqual(internal["crux_fwk_root"], "crux_framework_root")
        self.assertTrue(all(new.startswith(("crux_framework", "CRUX_FRAMEWORK")) for new in internal.values()))

    def test_44_internal_functions_take_the_hand_made_form(self):
        notes = [r for r in RMAP.rows if r.kind == "internal" and "inventory H" in r.note]
        self.assertEqual(len(notes), 44)
        forms = {r.old: r.new for r in notes}
        self.assertEqual(forms["crux_fwk_supv_port_channel_add"], "crux_framework_supv_port_add_channel")
        self.assertEqual(forms["crux_fwk_app_requests_init"], "crux_framework_requests_init")
        self.assertEqual(forms["crux_fwk_status_application"], "crux_framework_status_app")
        self.assertEqual(forms["crux_fwk_time_sync_port_sleep_ms"], "crux_framework_time_sync_port_msleep")

    def test_unreferenced_port_functions_are_renamed_only(self):
        internal = {r.old: r.new for r in RMAP.rows if r.kind == "internal"}
        for name in ("mgmt_port_start", "storage_port_bind", "supv_port_uptime_ms"):
            self.assertEqual(internal["crux_fwk_" + name], "crux_framework_" + name)

    def test_one_spelling_per_concept(self):
        pairs = {(r.old, r.new) for r in RMAP.rows}
        self.assertIn(("CRUX_FWK_SERVICE_COMMAND_LINE", "CRUX_FRAMEWORK_SERVICE_CLI"), pairs)
        self.assertIn(("CONFIG_CRUX_FWK_DEADLINE_COMMAND_LINE_MS", "CONFIG_CRUX_FRAMEWORK_DEADLINE_CLI_MS"), pairs)
        self.assertIn(("CRUX_FWK_DEPENDENCY_COMMAND_LINE", "CRUX_FRAMEWORK_DEPENDENCY_CLI"), pairs)
        self.assertIn(("CONFIG_CRUX_FWK_PREREQUISITE_COMMAND_LINE", "CONFIG_CRUX_FRAMEWORK_PREREQUISITE_CLI"), pairs)
        self.assertIn(("CRUX_FWK_DEADLINE_APPLICATION_MS", "CRUX_FRAMEWORK_DEADLINE_APP_MS"), pairs)
        self.assertEqual([], [r.new for r in RMAP.rows if "COMMAND_LINE" in r.new or "APPLICATION_MS" in r.new])

    def test_every_row_has_the_five_columns(self):
        # A lost tab moves the note into the path column, which then limits the row to a folder that
        # does not exist, so the row silently renames nothing.
        rows = [line for line in MAP.read_text().splitlines() if line.strip() and not line.startswith("#")]
        self.assertEqual([], [line for line in rows if len(line.split("\t")) != 5])

    def test_the_status_function_of_the_device_state_is_renamed(self):
        self.assertEqual(rewrite("crux_fwk_status_controller(t, n);"), "crux_framework_status_device(t, n);")

    def test_every_crux_fwk_name_has_a_new_name(self):
        self.assertEqual(RMAP.unchanged, set())

    def test_a_new_name_used_twice_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "map.tsv"
            bad.write_text("c\tcrux_fwk_a\tcrux_framework_x\t\t\ninternal\tcrux_fwk_b\tcrux_framework_x\t\t\n")
            with self.assertRaises(mn.MapError):
                mn.load_map(bad)

    def test_a_row_that_renames_an_internal_name_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "map.tsv"
            bad.write_text(
                "c\tcrux_fwk_app_port_call\tcrux_app_port_call\t\tbad\n"
                "keep\tcrux_fwk_app_port_call\tcrux_fwk_app_port_call\t\tinternal\n"
            )
            with self.assertRaises(mn.MapError):
                mn.load_map(bad)

    def test_a_duplicate_old_name_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "map.tsv"
            bad.write_text("c\tcrux_fwk_start\ta\t\t\nc\tcrux_fwk_start\tb\t\t\n")
            with self.assertRaises(mn.MapError):
                mn.load_map(bad)


class Rewrite(unittest.TestCase):
    def test_public_c_names(self):
        self.assertEqual(
            rewrite("crux_fwk_status_t s = crux_fwk_start(NULL); if (s != CRUX_FWK_OK) {}"),
            "crux_framework_status_t s = crux_framework_start(NULL); if (s != CRUX_FRAMEWORK_OK) {}",
        )

    def test_controller_state_view_renamed_by_meaning(self):
        self.assertEqual(
            rewrite("crux_fwk_app_controller_state(c)"), "crux_app_framework_state(c)"
        )

    def test_internal_names_take_the_framework_area_word(self):
        self.assertEqual(
            rewrite(
                "crux_fwk_app_port_call(); crux_fwk_app_requests_take();\n"
                "CRUX_FWK_CONTROLLER_OPERATIONAL; crux_fwk_retained_port_read(); crux_fwk_supv_port_channel_feed();\n"
                "crux_fwk_storage_port_mount(); CRUX_FWK_TEST_BOOT;\n"
            ),
            "crux_framework_app_port_call(); crux_framework_requests_take();\n"
            "CRUX_FRAMEWORK_DEVICE_OPERATIONAL; crux_framework_retained_port_read(); "
            "crux_framework_supv_port_feed_channel();\n"
            "crux_framework_storage_port_mount(); CRUX_FRAMEWORK_TEST_BOOT;\n",
        )

    def test_kconfig_both_forms(self):
        self.assertEqual(
            rewrite("CONFIG_CRUX_FWK=y\nCONFIG_CRUX_FWK_TIME_SYNC=y\nCONFIG_CRUX_FWK_DEADLINE_APPLICATION_MS=9\n", "prj.conf"),
            "CONFIG_CRUX_FRAMEWORK=y\nCONFIG_CRUX_FRAMEWORK_TIME_SYNC=y\nCONFIG_CRUX_FRAMEWORK_DEADLINE_APP_MS=9\n",
        )
        self.assertEqual(
            rewrite("config CRUX_FWK_REBOOT\n\tdepends on CRUX_FWK && CRUX_FWK_SUPERVISION\n", "Kconfig"),
            "config CRUX_FRAMEWORK_REBOOT\n\tdepends on CRUX_FRAMEWORK && CRUX_FRAMEWORK_SUPERVISION\n",
        )

    def test_kconfig_symbols_in_a_cmake_definition_option(self):
        self.assertEqual(
            rewrite("west build -- -DCONFIG_CRUX_FWK_TIME_SYNC=n -DCONFIG_CRUX_FWK_PREREQUISITE_TIME=y\n", "ci.toml"),
            "west build -- -DCONFIG_CRUX_FRAMEWORK_TIME_SYNC=n -DCONFIG_CRUX_FRAMEWORK_PREREQUISITE_TIME=y\n",
        )

    def test_kconfig_globs_and_templates(self):
        self.assertEqual(
            rewrite('options CONFIG_CRUX_FWK_* and CONFIG_CRUX_FWK_DEADLINE_*; "CONFIG_CRUX_FWK_${kind}"'),
            'options CONFIG_CRUX_FRAMEWORK_* and CONFIG_CRUX_FRAMEWORK_DEADLINE_*; "CONFIG_CRUX_FRAMEWORK_${kind}"',
        )

    def test_includes_and_angle_bracket_mentions(self):
        self.assertEqual(
            rewrite(
                "#include <crux/fwk/framework.h>\n#include \"crux/fwk/framework_management.h\"\n"
                "#include <crux/fwk/framework_test.h>\n#include <crux/fwk/version.h>\n"
                " * registered through <crux/fwk/framework_management.h>.\n"
            ),
            "#include <crux/app.h>\n#include \"crux/app_management.h\"\n"
            "#include <crux/framework_test.h>\n#include <crux/version.h>\n"
            " * registered through <crux/app_management.h>.\n",
        )

    def test_header_path_outside_include_syntax_is_left_for_review(self):
        text = "headers = ['framework/include/crux/fwk/framework.h']\n"
        self.assertEqual(rewrite(text, "scripts/check.py"), text)

    def test_version_macros_become_base_version(self):
        self.assertEqual(
            rewrite("CRUX_FWK_VERSION_MAJOR CRUX_FWK_VERSION_STRING"),
            "CRUX_VERSION_MAJOR CRUX_VERSION_STRING",
        )

    def test_header_guards(self):
        self.assertEqual(
            rewrite("#ifndef CRUX_FWK_MANAGEMENT_H\n#define CRUX_FWK_TEST_H\n#ifndef CRUX_FWK_H\n"),
            "#ifndef CRUX_APP_MANAGEMENT_H\n#define CRUX_FRAMEWORK_TEST_H\n#ifndef CRUX_FRAMEWORK_H\n",
        )

    def test_devicetree_labels_and_node_name(self):
        self.assertEqual(
            rewrite(
                "crux_fwk_storage: crux-fwk-storage {};\nDT_NODELABEL(crux_fwk_retained_ram)\n"
                "&crux_fwk_retained\n",
                "boards/x.overlay",
            ),
            "crux_framework_storage: crux-framework-storage {};\nDT_NODELABEL(crux_framework_retained_ram)\n"
            "&crux_framework_retained\n",
        )

    def test_test_only_devicetree_labels_take_the_area_word(self):
        self.assertEqual(
            rewrite("crux_fwk_disk: crux-fwk-disk { crux_fwk_partition: p {}; };\n", "tests/framework/storage/app.overlay"),
            "crux_framework_disk: crux-framework-disk { crux_framework_partition: p {}; };\n",
        )

    def test_twister_ids_and_tag(self):
        before = (
            "common:\n  tags:\n    - crux_fwk\n    - framework\ntests:\n"
            "  crux_fwk.native_sim.storage:\n    {}\n"
            "  crux_fwk.native_sim.storage_port.no_format:\n    {}\n"
            "  crux_fwk.native_sim.storage_port.store_root_refused: {}\n"
            "  product.application.start: {}\n"
        )
        after = (
            "common:\n  tags:\n    - framework\ntests:\n"
            "  crux.framework.native_sim.storage:\n    {}\n"
            "  crux.framework.native_sim.storage_port.no_format:\n    {}\n"
            "  crux.framework.native_sim.storage_port.store_root_refused: {}\n"
            "  crux.framework.product.start: {}\n"
        )
        self.assertEqual(rewrite(before, "tests/framework/storage/testcase.yaml"), after)

    def test_twister_id_in_a_check_script(self):
        self.assertEqual(
            rewrite('if "crux_fwk.native_sim.base" in name: -path \'*crux_fwk.native_sim.application*\'', "scripts/ci/checks.toml"),
            'if "crux.framework.native_sim.base" in name: -path \'*crux.framework.native_sim.application*\'',
        )

    def test_cmake_targets(self):
        before = (
            "add_library(crux_fwk_api INTERFACE)\nadd_library(crux::fwk ALIAS crux_fwk_api)\n"
            "zephyr_library_named(crux_fwk)\nfunction(crux_fwk_image)\n"
            "set(crux_fwk_root x)\n"
        )
        after = (
            "add_library(crux_framework_api INTERFACE)\nadd_library(crux::framework ALIAS crux_framework_api)\n"
            "zephyr_library_named(crux_framework)\nfunction(crux_framework_image)\n"
            "set(crux_framework_root x)\n"
        )
        self.assertEqual(rewrite(before, "framework/CMakeLists.txt"), after)

    def test_cmake_only_names_unchanged_outside_cmake(self):
        text = 'tag = "crux_fwk" ; compose\n'
        self.assertEqual(rewrite(text, "framework/src/x.c"), text)

    def test_compose_library_only_in_framework_cmake(self):
        self.assertEqual(
            rewrite(
                'add_library(compose STATIC a.c)\nadd_subdirectory("${crux_fwk_root}/framework/compose" compose)\n',
                "framework/compose/CMakeLists.txt",
            ),
            'add_library(crux_framework_compose STATIC a.c)\nadd_subdirectory("${crux_framework_root}/framework/compose" crux_framework_compose)\n',
        )
        text = "add_library(compose STATIC a.c)\n"
        self.assertEqual(rewrite(text, "components/x/CMakeLists.txt"), text)

    def test_host_test_targets_keep_source_file_names(self):
        self.assertEqual(
            rewrite(
                "add_executable(test_startup test_startup.c)\nadd_test(NAME startup COMMAND test_startup)\n"
                "add_executable(fuzz_${name}_corpus d.c)\nadd_executable(fuzz_${name} ${fuzz_sources_${name}})\n",
                "tests/framework/host/CMakeLists.txt",
            ),
            "add_executable(crux_framework_startup_test test_startup.c)\n"
            "add_test(NAME startup COMMAND crux_framework_startup_test)\n"
            "add_executable(crux_framework_fuzz_${name}_corpus d.c)\n"
            "add_executable(crux_framework_fuzz_${name} ${fuzz_sources_${name}})\n",
        )

    def test_operator_facing_strings_unchanged(self):
        text = (
            '#define CERTIFICATE_DNS_NAME "crux-controller"\n'
            '    CRUX_FWK_PROJECT_VERSION="crux-controller-framework")\n'
            '    MANAGEMENT_PROJECT_VERSION="crux-controller-management"\n'
        )
        renamed = text.replace("CRUX_FWK_PROJECT_VERSION", "CRUX_FRAMEWORK_PROJECT_VERSION")
        self.assertEqual(rewrite(text, "framework/compose/management_start.c"), renamed)
        self.assertEqual(rewrite(text, "framework/CMakeLists.txt"), renamed)

    def test_rewrite_is_idempotent(self):
        once = rewrite((FIXTURES / "framework_h_c1dbd2e6.h.in").read_text(), "framework/include/crux/fwk/framework.h")
        self.assertEqual(rewrite(once, "framework/include/crux/fwk/framework.h"), once)


class HeaderSplit(unittest.TestCase):
    def setUp(self):
        renamed = rewrite((FIXTURES / "framework_h_c1dbd2e6.h.in").read_text(), "framework/include/crux/fwk/framework.h")
        self.framework_h, self.app_h = mn.split_framework_header(renamed)

    def test_framework_h_names_the_descriptor_by_its_tag_only(self):
        self.assertIn("struct crux_app;", self.framework_h)
        self.assertIn("crux_framework_start(const struct crux_app *app);", self.framework_h)
        self.assertNotIn("crux_app_", self.framework_h)
        self.assertNotIn("#include <crux/app.h>", self.framework_h)
        self.assertIn("typedef struct crux_app {", self.app_h)
        self.assertIn("} crux_app_t;", self.app_h)

    def test_start_and_framework_types_in_framework_h(self):
        for name in ("crux_framework_start(", "} crux_framework_status_t;", "} crux_framework_state_t;",
                     "} crux_framework_service_t;", "} crux_framework_health_t;", "#define CRUX_FRAMEWORK_H"):
            self.assertIn(name, self.framework_h)
            self.assertNotIn(name, self.app_h)

    def test_application_interface_in_app_h(self):
        for name in ("crux_app_channel_register(", "crux_app_channel_feed(", "crux_app_data_root(",
                     "crux_app_user_data(", "crux_app_framework_state(", "crux_app_service_health(",
                     "crux_app_report_fault(", "} crux_app_result_t;", "} crux_app_stop_reason_t;",
                     "} crux_app_channel_t;", "typedef struct crux_app_context crux_app_context_t;",
                     "#define CRUX_APP_H", "#include <crux/framework.h>"):
            self.assertIn(name, self.app_h)
            self.assertNotIn(name, self.framework_h)

    def test_headers_compile_alone_and_together(self):
        cc = shutil.which("cc")
        if cc is None:
            self.skipTest("no C compiler")
        with tempfile.TemporaryDirectory() as tmp:
            inc = Path(tmp) / "crux"
            inc.mkdir()
            (inc / "framework.h").write_text(self.framework_h)
            (inc / "app.h").write_text(self.app_h)
            units = {
                "fw.c": "#include <crux/framework.h>\nint f(void){return crux_framework_start(NULL)==CRUX_FRAMEWORK_OK;}\n",
                "app.c": (
                    "#include <crux/app.h>\n#include <crux/framework.h>\n"
                    "static int i(crux_app_context_t *c){crux_app_channel_t ch;"
                    "return crux_app_channel_register(c,\"x\",1,&ch)==CRUX_APP_OK"
                    "&&crux_app_framework_state(c)==CRUX_FRAMEWORK_STATE_STARTING;}\n"
                    "static const crux_app_t a={.init=i,.user_data=0};\n"
                    "int g(void){return crux_framework_start(&a);}\n"
                ),
            }
            for name, src in units.items():
                (Path(tmp) / name).write_text(src)
                r = subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsyntax-only",
                                    "-I", tmp, str(Path(tmp) / name)], capture_output=True, text=True)
                self.assertEqual(r.returncode, 0, r.stderr)


def run_cli(*args):
    return subprocess.run([sys.executable, str(SCRIPT), *args], capture_output=True, text=True)


class TreeRun(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_product_fixture(self):
        shutil.copytree(FIXTURES / "product" / "before", self.root, dirs_exist_ok=True)
        r = run_cli("--map", str(MAP), str(self.root))
        self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        self.assertEqual(read_tree(self.root), read_tree(FIXTURES / "product" / "after"))

    def test_second_run_changes_nothing(self):
        shutil.copytree(FIXTURES / "product" / "before", self.root, dirs_exist_ok=True)
        run_cli("--map", str(MAP), str(self.root))
        first = read_tree(self.root)
        r = run_cli("--map", str(MAP), "--check", str(self.root))
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertEqual(read_tree(self.root), first)

    def test_check_mode_reports_and_writes_nothing(self):
        shutil.copytree(FIXTURES / "product" / "before", self.root, dirs_exist_ok=True)
        r = run_cli("--map", str(MAP), "--check", str(self.root))
        self.assertEqual(r.returncode, 1)
        self.assertIn("app/src/main.c", r.stdout)
        self.assertEqual(read_tree(self.root), read_tree(FIXTURES / "product" / "before"))

    def test_retained_records_unchanged(self):
        files = {
            "docs/evidence/m5/run.md": "crux_fwk_start CONFIG_CRUX_FWK=y\n",
            "docs/history/old.md": "<crux/fwk/framework.h>\n",
            "docs/framework/changelog.md": "`crux_fwk_start`\n",
            "import-ctl/CHANGELOG.md": "`crux::fwk`\n",
            "docs/naming-registry.md": "| `config CRUX_FWK` | `CONFIG_CRUX_FWK_...` |\n",
            "scripts/framework/check_retired_prefix.py": "OLD = 'crux_fwk'\n",
            "tests/framework/tooling/test_check_retired_prefix.py": "crux_fwk_start CRUX_FWK_OK\n",
        }
        write_tree(self.root, files)
        r = run_cli("--map", str(MAP), str(self.root))
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(read_tree(self.root), files)

    def test_the_removed_framework_record_folders_are_no_longer_retained(self):
        # The framework's findings notes and setup-check history are deleted; a file under either folder is
        # renamed like any other.
        files = {
            "docs/framework/findings/board.md": "CONFIG_CRUX_FWK_SUPERVISION\n",
            "docs/framework/history/x.md": "crux::fwk\n",
        }
        write_tree(self.root, files)
        r = run_cli("--map", str(MAP), str(self.root))
        self.assertEqual(r.returncode, 0, r.stderr)
        after = read_tree(self.root)
        for name, before in files.items():
            self.assertNotEqual(before, after[name], name)

    def test_binary_file_unchanged(self):
        data = b"\x00\x01crux_fwk_start\xff"
        (self.root / "blob.bin").write_bytes(data)
        run_cli("--map", str(MAP), str(self.root))
        self.assertEqual((self.root / "blob.bin").read_bytes(), data)

    def test_layout_moves_splits_and_removes_headers(self):
        inc = self.root / "framework" / "include" / "crux" / "fwk"
        inc.mkdir(parents=True)
        shutil.copy(FIXTURES / "framework_h_c1dbd2e6.h.in", inc / "framework.h")
        (inc / "framework_management.h").write_text(
            "#ifndef CRUX_FWK_MANAGEMENT_H\n#define CRUX_FWK_MANAGEMENT_H\n#include <crux/fwk/framework.h>\n#endif\n")
        (inc / "framework_test.h").write_text("#ifndef CRUX_FWK_TEST_H\n#define CRUX_FWK_TEST_H\n#endif\n")
        (inc / "version.h").write_text("#ifndef CRUX_FWK_VERSION_H\n#define CRUX_FWK_VERSION_MAJOR 0\n#endif\n")
        r = run_cli("--map", str(MAP), "--layout", str(self.root))
        self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        out = self.root / "framework" / "include" / "crux"
        self.assertEqual(sorted(p.name for p in out.iterdir()), ["app.h", "app_management.h", "framework.h"])
        self.assertIn("#include <crux/app.h>", (out / "app_management.h").read_text())
        test_h = self.root / "framework" / "test" / "include" / "crux" / "framework_test.h"
        self.assertIn("#define CRUX_FRAMEWORK_TEST_H", test_h.read_text())
        self.assertIn("crux_framework_start(", (out / "framework.h").read_text())
        r2 = run_cli("--map", str(MAP), "--layout", "--check", str(self.root))
        self.assertEqual(r2.returncode, 0, r2.stdout)

    def test_report_lists_leftovers_collisions_and_protected_files(self):
        write_tree(self.root, {
            "AGENTS.md": "x\n",
            "scripts/framework/check.py": "PREFIX = 'crux_fwk_'\nH = 'include/crux/fwk/framework.h'\ncrux_fwk_start()\n",
            "framework/src/a.c": "crux_fwk_app_port_call(); int crux_app_t; crux_fwk_app_t d; crux_fwk_mystery();\n",
            "docs/evidence/e.md": "crux_fwk_mystery\n",
        })
        report = self.root / "report.txt"
        r = run_cli("--map", str(MAP), "--report", str(report), str(self.root))
        self.assertEqual(r.returncode, 0, r.stderr)
        text = report.read_text()
        self.assertIn("leftover scripts/framework/check.py:1: crux_fwk_", text)
        self.assertIn("leftover scripts/framework/check.py:2: crux/fwk/", text)
        self.assertNotIn("crux_fwk_app_port_call", text)
        self.assertIn("leftover framework/src/a.c:1: crux_fwk_mystery", text)
        self.assertIn("collision framework/src/a.c: crux_app_t", text)
        self.assertIn("protected scripts/framework/check.py", text)
        self.assertNotIn("docs/evidence", text)
        self.assertNotIn("protected AGENTS.md", text)

    def test_renamed_tree_reports_no_collision_for_scoped_rows(self):
        write_tree(self.root, {
            "tests/framework/host/CMakeLists.txt": "add_executable(crux_framework_startup_test test_startup.c)\n",
            "tests/framework/host/test_startup.c": "/* test_startup: startup order */\n",
            "framework/compose/CMakeLists.txt": "add_library(crux_framework_compose STATIC a.c)\n",
            "framework/compose/a.c": "/* the compose step */\n",
        })
        report = self.root.parent / (self.root.name + "-report.txt")
        r = run_cli("--map", str(MAP), "--check", "--report", str(report), str(self.root))
        self.assertEqual(r.returncode, 0, r.stdout)
        self.assertNotIn("collision", report.read_text())
        report.unlink()

    def test_run_that_would_change_an_internal_name_writes_nothing(self):
        bad = self.root.parent / (self.root.name + "-map.tsv")
        bad.write_text("kconfig-glob\tCRUX_FWK_\tX_\t\t\nkeep\tCRUX_FWK_TEST_BOOT\tCRUX_FWK_TEST_BOOT\t\t\n")
        write_tree(self.root, {"a.c": "/* CRUX_FWK_TEST_BOOT* */\n"})
        r = run_cli("--map", str(bad), str(self.root))
        bad.unlink()
        self.assertEqual(r.returncode, 2, r.stdout)
        self.assertIn("CRUX_FWK_TEST_BOOT", r.stderr)
        self.assertEqual(read_tree(self.root), {"a.c": "/* CRUX_FWK_TEST_BOOT* */\n"})

    def test_kept_names_counted_before_and_after(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "map.tsv"
            path.write_text("keep\tcrux_fwk_held\tcrux_fwk_held\t\t\n")
            rmap = mn.load_map(path)
        before = {"x.c": "crux_fwk_held(); crux_fwk_held();"}
        after = {"x.c": "crux_fwk_held();"}
        with self.assertRaises(mn.KeepError):
            mn.check_keep_counts(before, after, rmap)
        mn.check_keep_counts(before, dict(before), rmap)


if __name__ == "__main__":
    unittest.main()
