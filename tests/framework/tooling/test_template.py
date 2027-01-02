# SPDX-License-Identifier: Apache-2.0
"""Checks of the starter image, templates/product (ADR-0032 M2, specification section 7.5, criteria 47 to 49).

The rules held here:

- the folder is a west manifest repository with app/, its CMake file, prj.conf, main() in
  src/main.c and the descriptor in src/app.c, the board files of native_sim and of the reference
  board, and a first test;
- the manifest names the framework, imports its manifest (so Crux comes at the framework's pin),
  follows main until the joining steps pin it, and holds the record of the template revision;
- main() passes the descriptor of app.c, with the four mandatory entries, to the start function,
  and the first test and the CI run look for the log lines that the entries write;
- prj.conf holds no board value, no symbol is set in prj.conf and again in a board file, and the
  reference board files give the values of the base image on that board;
- the README documents the joining steps that the joining test runs.
"""

import pathlib
import re
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[3]
TEMPLATE = ROOT / "templates" / "product"
APP = TEMPLATE / "app"
BOARDS = APP / "boards"
REFERENCE = "mimxrt1060_evk_mimxrt1062_qspi"
SSH_SUFFIXES = ("wolf_ssh", "web_ssh")


def assignments(path):
    """{symbol: value} of a Kconfig fragment."""
    found = {}
    for line in path.read_text().splitlines():
        line = line.strip()
        if line.startswith("CONFIG_"):
            symbol, value = line.split("=", 1)
            found[symbol] = value
    return found


def code(path):
    """The text of a C file without its comments."""
    text = re.sub(r"/\*.*?\*/", "", path.read_text(), flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def readme_block(heading):
    """The first ```sh block under a heading of templates/product/README.md, as a list of lines."""
    text = (TEMPLATE / "README.md").read_text()
    section = text.split(f"\n## {heading}\n", 1)[1].split("\n## ", 1)[0]
    block = re.search(r"```sh\n(.*?)\n```", section, re.DOTALL)
    return block.group(1).splitlines()


def zephyr_board_names(board, qualifiers, revision=""):
    """The board file names that Zephyr merges for a board target: zephyr_build_string() of Zephyr
    v4.5.0 cmake/modules/extensions.cmake with MERGE, for the full and the short qualifiers (the
    short form drops the first qualifier). A bare board name is not among them when the target has
    qualifiers."""
    segments = qualifiers.split("/")
    names = []
    for parts in (segments, segments[1:]):
        full = "_".join([board, *parts] + ([revision] if revision else []))
        variant = "_".join([board, *parts])
        for name in (full, variant):
            if name not in names:
                names.append(name)
    return names


class Layout(unittest.TestCase):
    def test_every_board_file_is_named_as_zephyr_merges_it(self):
        # A board file under another name is silently ignored: the copy then builds without it.
        allowed = set(zephyr_board_names("native_sim", "native/64")) | set(
            zephyr_board_names("mimxrt1060_evk", "mimxrt1062/qspi", "B"))
        self.assertNotIn("native_sim", allowed)
        # The file suffixes of the SSH builds (README.md, "Serve SSH and SFTP"): Zephyr takes
        # boards/<name>_<suffix>.conf in its place with -DFILE_SUFFIX=<suffix>, and only then
        # (zephyr_file_suffix() of Zephyr's cmake/modules/extensions.cmake).
        for suffix in SSH_SUFFIXES:
            self.assertTrue((BOARDS.parent / f"prj_{suffix}.conf").is_file(), suffix)
        allowed |= {f"{name}_{suffix}" for name in allowed for suffix in SSH_SUFFIXES}
        files = sorted(BOARDS.iterdir())
        self.assertTrue(files)
        for path in files:
            with self.subTest(name=path.name):
                self.assertIn(path.suffix, (".conf", ".overlay"))
                self.assertIn(path.stem, allowed)

    def test_the_folder_has_the_files_of_a_product_repository(self):
        for name in ("README.md", "west.yml", ".gitignore", "app/CMakeLists.txt", "app/prj.conf",
                     "app/src/main.c", "app/src/app.c", "app/testcase.yaml", "app/boards/native_sim_native_64.conf",
                     "app/boards/native_sim_native_64.overlay", f"app/boards/{REFERENCE}.conf",
                     f"app/boards/{REFERENCE}.overlay"):
            with self.subTest(name=name):
                self.assertTrue((TEMPLATE / name).is_file(), name)

    def test_the_build_folders_are_ignored(self):
        self.assertIn("/build/", (TEMPLATE / ".gitignore").read_text().splitlines())


class Manifest(unittest.TestCase):
    def setUp(self):
        self.manifest = yaml.safe_load((TEMPLATE / "west.yml").read_text())["manifest"]

    def test_crux_is_the_one_project_and_imports_its_manifest_without_the_wolf_projects(self):
        projects = {p["name"]: p for p in self.manifest["projects"]}
        self.assertEqual(["crux"], list(projects))
        self.assertEqual(["wolfssl", "wolfssh", "wolfpsa"], projects["crux"]["import"]["name-blocklist"])
        self.assertEqual("product-x", self.manifest["self"]["path"])

    def test_the_remote_is_the_one_of_this_repository(self):
        # This repository is wonny-labs/crux on GitHub (README.md); a copy fetches it from there.
        remotes = {r["name"]: r["url-base"] for r in self.manifest["remotes"]}
        project = self.manifest["projects"][0]
        self.assertEqual("https://github.com/wonny-labs/crux",
                         f"{remotes[project['remote']]}/{project.get('repo-path', project['name'])}")

    def test_the_template_follows_main_until_the_joining_steps_pin_it(self):
        self.assertEqual("main", self.manifest["projects"][0]["revision"])
        self.assertEqual("none", self.manifest["self"]["userdata"]["template-revision"])

    def test_the_mbed_framework_test_and_boot_groups_are_on_and_no_other_optional_group(self):
        # crux-boot brings MCUboot for the signed build of app/sysbuild.conf.
        self.assertEqual(["+crux-secure-management", "+crux-framework-test", "+crux-boot"],
                         self.manifest["group-filter"])


class Application(unittest.TestCase):
    def test_main_passes_the_descriptor_of_app_c_with_the_four_entries(self):
        app = code(APP / "src" / "app.c")
        for entry in ("init", "start", "stop", "safe_state"):
            with self.subTest(entry=entry):
                self.assertRegex(app, rf"\.{entry}\s*=\s*product_{entry},")
        self.assertRegex(app, r"(?m)^const crux_app_t product_app = \{")
        self.assertRegex(code(APP / "src" / "app.h"), r"extern const crux_app_t product_app;")
        main = code(APP / "src" / "main.c")
        self.assertRegex(main, r"crux_framework_start\(&product_app\)")
        self.assertIn('#include "app.h"', main)
        self.assertNotRegex(main, r"product_(init|start|stop|safe_state)")

    def test_the_sources_are_main_c_and_app_c(self):
        # ADR-0032 M2: the starter image's sources are src/main.c and src/app.c; app.h declares the
        # descriptor between them.
        self.assertEqual(["app.c", "app.h", "main.c"], sorted(p.name for p in (APP / "src").iterdir()))

    def test_main_names_no_board_and_no_path_of_the_framework(self):
        for path in (APP / "src" / "main.c", APP / "src" / "app.c", APP / "src" / "app.h", APP / "CMakeLists.txt"):
            text = path.read_text().lower()
            for word in ("mimxrt", "rt1060", "evkb", "native_sim", "crux-controller", "../", "framework/src"):
                with self.subTest(path=path.name, word=word):
                    self.assertNotIn(word, text)

    def test_the_cmake_file_links_the_interface_and_calls_the_image_function(self):
        text = (APP / "CMakeLists.txt").read_text()
        # app.c includes <crux/logging.h>, so the copy links its public usage target too: the
        # framework's target does not pass Crux's include directories on (seen in a nightly run).
        self.assertIn("target_link_libraries(app PRIVATE crux::framework crux::logging)", text)
        self.assertIn("<crux/logging.h>", (APP / "src" / "app.c").read_text())
        self.assertIn("crux_framework_image()", text)
        self.assertIn("target_sources(app PRIVATE src/main.c src/app.c)", text)

    def test_the_first_test_looks_for_the_lines_that_main_writes_in_order(self):
        test = yaml.safe_load((APP / "testcase.yaml").read_text())
        config = test["common"]["harness_config"]
        self.assertEqual("console", test["common"]["harness"])
        self.assertIs(True, config["ordered"])
        tag = re.search(r'#define PRODUCT_LOG_TAG "([^"]+)"', (APP / "src" / "app.c").read_text()).group(1)
        self.assertEqual([rf"app\.{tag}: init", rf"app\.{tag}: start"], config["regex"])
        source = code(APP / "src" / "app.c")
        self.assertIn('product_log("init")', source)
        self.assertIn('product_log("start")', source)
        # A declared tag prints as the source app.<tag>, an undeclared one as text after crux_logging.
        self.assertRegex(f"[00:00:01.000,000] <inf> app.{tag}: init", config["regex"][0])
        self.assertNotRegex(f"[00:00:01.000,000] <inf> crux_logging: {tag}: init", config["regex"][0])


class LogSources(unittest.TestCase):
    """The log source of the product's tag, declared in the module of the product repository."""

    LOGGING = TEMPLATE / "logging"

    def test_the_tag_of_app_c_is_declared_once(self):
        tag = re.search(r'#define PRODUCT_LOG_TAG "([^"]+)"', (APP / "src" / "app.c").read_text()).group(1)
        source = code(self.LOGGING / "log_sources.c")
        self.assertIn("#include <crux/logging_zephyr.h>", source)
        self.assertEqual([tag], re.findall(r"(?m)^CRUX_LOG_SOURCE_DEFINE\((\w+)\);", source))

    def test_the_module_builds_it_as_a_zephyr_library_when_crux_logging_is_on(self):
        # A Zephyr library is linked whole, so the linker keeps the record. Tests of the module's
        # drivers build without Crux Logging, where the target crux::logging_zephyr does not exist.
        self.assertRegex((TEMPLATE / "CMakeLists.txt").read_text(), r"(?m)^add_subdirectory\(logging\)$")
        text = (self.LOGGING / "CMakeLists.txt").read_text()
        for line in ("if(NOT CONFIG_CRUX_LOGGING)\n  return()\nendif()", "zephyr_library_named(product_log_sources)",
                     "zephyr_library_sources(log_sources.c)", "zephyr_library_link_libraries(crux::logging_zephyr)"):
            with self.subTest(line=line):
                self.assertIn(line, text)


class Configuration(unittest.TestCase):
    BOARD_WORDS = ("NATIVE", "MCUX", "RT1060", "IMX", "NXP", "FAKE_ENTROPY", "PICOLIBC", "EMUL",
                   "START_WITHOUT_WATCHDOG", "NET_CONFIG_MY", "BIND_ADDRESS", "TIME_SERVER", "LOOPBACK",
                   "RETENTION", "RETAINED_MEM", "MAIN_STACK_SIZE", "_COUNT", "HW_STACK_PROTECTION")

    def test_prj_conf_turns_the_framework_on_and_holds_no_board_value(self):
        common = assignments(APP / "prj.conf")
        self.assertEqual("y", common["CONFIG_CRUX_FRAMEWORK"])
        for symbol in common:
            for word in self.BOARD_WORDS:
                with self.subTest(symbol=symbol, word=word):
                    self.assertNotIn(word, symbol)

    def test_no_symbol_is_set_in_prj_conf_and_again_in_a_board_file(self):
        common = set(assignments(APP / "prj.conf"))
        for path in sorted(BOARDS.glob("*.conf")):
            # The SSH builds of the reference board share one UART (test_framework_ssh.py), so they turn
            # off two symbols of every other build. Zephyr never merges those files with prj.conf.
            replaced = ({"CONFIG_LOG_BACKEND_UART", "CONFIG_UART_CONSOLE"}
                        if path.stem in {f"{REFERENCE}_{suffix}" for suffix in SSH_SUFFIXES} else set())
            with self.subTest(board=path.name):
                self.assertEqual(replaced, common & set(assignments(path)))

    def test_the_reference_board_has_the_values_of_the_base_image(self):
        # The base image builds for this board in CI (tests/framework/fixture/image/prj.conf with tests/framework/fixture/image/conf/base.conf).
        merged = {**assignments(APP / "prj.conf"), **assignments(BOARDS / f"{REFERENCE}.conf")}
        base = {**assignments(ROOT / "tests" / "framework" / "fixture" / "image" / "prj.conf"), **assignments(ROOT / "tests" / "framework" / "fixture" / "image" / "conf" / "base.conf")}
        # The template has an application and so a table of roles; the base image has neither.
        self.assertEqual({**base, "CONFIG_CRUX_FRAMEWORK_PRODUCT_ROLES": "y"}, merged)

    def test_the_reference_board_overlay_has_the_roles_of_the_base_image(self):
        text = (BOARDS / f"{REFERENCE}.overlay").read_text()
        for role in ("crux-serial0 = &lpuart3;", "crux-watchdog0 = &wdog0;", "zephyr,log-uart = &logging_uarts;",
                     "crux_framework_storage: crux-framework-storage", "crux_framework_retained: retention@0",
                     "local-mac-address", "reg = <0x20200000 0x76f00>;"):
            with self.subTest(role=role):
                self.assertIn(role, text)

    def test_only_native_sim_starts_without_a_watchdog_and_uses_the_test_entropy(self):
        native = assignments(BOARDS / "native_sim_native_64.conf")
        reference = assignments(BOARDS / f"{REFERENCE}.conf")
        self.assertEqual("y", native["CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG"])
        self.assertNotIn("CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG", reference)
        for symbol in ("CONFIG_FAKE_ENTROPY_NATIVE_SIM", "CONFIG_TEST_RANDOM_GENERATOR", "CONFIG_SHELL",
                       "CONFIG_CRUX_DEVELOPMENT_IMAGE", "CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS",
                       "CONFIG_CRUX_FRAMEWORK_FAULT_COMMAND"):
            with self.subTest(symbol=symbol):
                self.assertNotEqual("y", reference.get(symbol, assignments(APP / "prj.conf").get(symbol)))
        self.assertEqual("y", reference["CONFIG_STACK_CANARIES"])
        self.assertEqual("y", reference["CONFIG_HW_STACK_PROTECTION"])
        self.assertEqual("n", assignments(APP / "prj.conf")["CONFIG_TASK_WDT_HW_FALLBACK"])

    def test_the_native_sim_overlay_has_the_roles_that_the_framework_looks_up(self):
        text = (BOARDS / "native_sim_native_64.overlay").read_text()
        for role in ("crux-serial0 = &console_emul;", "zephyr,log-uart = &logging_uarts;",
                     "crux_framework_storage: crux-framework-storage", "zephyr,uart-emul"):
            with self.subTest(role=role):
                self.assertIn(role, text)


def prose(path):
    """The text of a file with comment markers removed and white space collapsed, so that a sentence
    wrapped across comment lines reads as one line."""
    lines = [re.sub(r"^\s*(?:#|/\*|\*/|\*)?\s?", "", line) for line in path.read_text().splitlines()]
    return " ".join(" ".join(lines).replace("*/", " ").split())


def sysbuild_assignments(path):
    """{symbol: value} of the SB_CONFIG_ lines of a sysbuild Kconfig fragment."""
    return dict(line.strip().split("=", 1) for line in path.read_text().splitlines()
                if line.strip().startswith("SB_CONFIG_"))


class SecureBoot(unittest.TestCase):
    """The signed build of the reference board: sysbuild with MCUboot, read only with --sysbuild."""

    SYSBUILD = APP / "sysbuild"

    def test_sysbuild_turns_on_mcuboot_in_the_mode_that_crux_builds(self):
        # scripts/test-boot-composition.sh builds RAM load with revert and ECDSA P-256 for this board.
        self.assertEqual({"SB_CONFIG_BOOTLOADER_MCUBOOT": "y", "SB_CONFIG_MCUBOOT_MODE_RAM_LOAD_WITH_REVERT": "y",
                          "SB_CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": "y"},
                         sysbuild_assignments(APP / "sysbuild.conf"))

    def test_no_file_of_the_template_sets_a_signing_key(self):
        # A product passes its own key on the command line; the repository holds none.
        for path in sorted(TEMPLATE.rglob("*")):
            with self.subTest(file=str(path.relative_to(TEMPLATE))):
                self.assertNotIn(path.suffix, (".pem", ".key", ".der", ".crt"))
        for path in sorted(APP.rglob("*")):
            if path.is_file() and path.suffix in (".conf", ".txt", ".cmake"):
                settings = [line for line in path.read_text().splitlines()
                            if line.strip() and not line.lstrip().startswith("#")]
                with self.subTest(file=path.name):
                    self.assertFalse([line for line in settings if "KEY_FILE" in line or ".pem" in line])

    def test_mcuboot_keeps_its_ram_in_ocram2_and_loads_the_image_into_the_sdram(self):
        conf = assignments(self.SYSBUILD / "mcuboot.conf")
        self.assertEqual("0x80000000", conf["CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START"])
        self.assertEqual("33554432", conf["CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE"])
        overlay = (self.SYSBUILD / "mcuboot.overlay").read_text()
        self.assertIn("zephyr,sram = &ocram2;", overlay)
        # The file replaces MCUboot's own app.overlay (sysbuild_extensions.cmake), so it repeats its
        # code partition.
        self.assertIn("zephyr,code-partition = &boot_partition;", overlay)

    def test_mcuboot_writes_the_build_record_that_its_sbom_reads(self):
        # zephyr.meta in the MCUboot image folder gives scripts/write-mcuboot-spdx.py the MCUboot
        # revision; Zephyr writes it only when the image sets the option.
        self.assertEqual("y", assignments(self.SYSBUILD / "mcuboot.conf").get("CONFIG_BUILD_OUTPUT_META"))

    def test_mcuboot_leaves_the_retained_region_of_the_framework_alone(self):
        # Crux's boot composition puts MCUboot's shared boot information at 0x2027ff00, where the
        # template keeps the framework's retained region, so the template shares no boot data and
        # MCUboot's RAM ends where the application's OCRAM2 ends.
        conf = assignments(self.SYSBUILD / "mcuboot.conf")
        for symbol in ("CONFIG_BOOT_SHARE_DATA", "CONFIG_BOOT_SHARE_DATA_BOOTINFO", "CONFIG_RETENTION"):
            with self.subTest(symbol=symbol):
                self.assertNotEqual("y", conf.get(symbol))
        trim = "reg = <0x20200000 0x76f00>;"
        self.assertIn(trim, (self.SYSBUILD / "mcuboot.overlay").read_text())
        self.assertIn(trim, (BOARDS / f"{REFERENCE}.overlay").read_text())
        self.assertNotIn("bootloader-info", (self.SYSBUILD / "mcuboot.overlay").read_text())

    def test_the_memory_that_a_reset_keeps_starts_where_ocram2_ends(self):
        # The crash record, the last log lines and the retained region, without a gap or an overlap, up
        # to the end of the 512 KiB of OCRAM2. test_mcuboot_leaves_... holds the end of OCRAM2 in MCUboot.
        text = (BOARDS / f"{REFERENCE}.overlay").read_text()
        end = 0x20200000 + 0x76f00
        for label, size in (("crux_framework_crash", 0x8000), ("crux_log_file_kept", 0x1000),
                            ("crux_framework_retained", 0x100)):
            with self.subTest(label=label):
                node = re.search(rf"retained-ram@{end:x} {{(.*?)\n    }};", text, re.S)
                self.assertIsNotNone(node, f"no memory at 0x{end:x}")
                self.assertIn(f"reg = <0x{end:x} 0x{size:x}>;", node[1])
                self.assertIn('compatible = "zephyr,retained-ram";', node[1])
                self.assertIn(f"{label}: ", node[1])
            end += size
        self.assertEqual(0x20280000, end)

    def test_the_files_say_that_mcuboot_runs_from_the_flash_and_keeps_its_ram_in_ocram2(self):
        # The code partition is the boot partition, so MCUboot runs in place from the QSPI Flash;
        # only zephyr,sram is in OCRAM2.
        sentence = ("MCUboot runs from the QSPI Flash and keeps its RAM in OCRAM2, so copying the application "
                    "into the SDRAM cannot overwrite it")
        for path in (TEMPLATE / "README.md", self.SYSBUILD / "mcuboot.conf", self.SYSBUILD / "mcuboot.overlay"):
            text = prose(path)
            with self.subTest(file=path.name):
                self.assertIn(sentence, text)
                self.assertNotIn("runs from OCRAM2", text)

    def test_the_native_sim_test_does_not_use_sysbuild(self):
        self.assertNotIn("sysbuild", (APP / "testcase.yaml").read_text())


class Readme(unittest.TestCase):
    def test_the_joining_steps_copy_pin_commit_and_update(self):
        steps = readme_block("Start a product")
        self.assertEqual("cp -R crux/templates/product product-workspace/product-x", steps[1])
        # The copy is pinned to the commit of the clone before the first west command and build.
        self.assertEqual('python3 crux/scripts/update-crux-pin.py --manifest product-workspace/product-x/west.yml '
                         '--to "$(git -C crux rev-parse HEAD)"', steps[2])
        self.assertEqual(["west init -l product-x", "west update"], steps[-2:])
        for step in steps:
            with self.subTest(step=step):
                self.assertNotRegex(step, r"<[^>]+>")  # no placeholder: the joining test runs the steps

    def test_the_steps_say_where_a_product_workspace_may_not_sit(self):
        # west v1.5.0 refuses west init below an existing workspace, and when ZEPHYR_BASE points
        # into one; the Dev Container's /workspace is Crux's own workspace.
        text = (TEMPLATE / "README.md").read_text().split("\n## Start a product\n", 1)[1].split("```sh", 1)[0]
        for phrase in ("must not be inside another west workspace",
                       "Unset `ZEPHYR_BASE` if it points into a west workspace", "already initialized",
                       "`/workspace`"):
            with self.subTest(phrase=phrase):
                self.assertIn(phrase, text)

    def test_the_steps_run_in_a_new_folder_not_in_the_development_workspace(self):
        # The parent folder of a Crux development clone is Crux's own west workspace, so the steps
        # cannot run "in the folder that holds the clone" of the normal layout.
        text = (TEMPLATE / "README.md").read_text().split("\n## Start a product\n", 1)[1].split("```sh", 1)[0]
        self.assertNotIn("in the folder that holds the clone", text)
        self.assertIn("new, empty folder", text)
        self.assertIn("parent folder of a Crux development clone", text)

    def test_the_steps_say_where_the_copy_fetches_crux_from(self):
        # A team whose Crux comes from another Git host must change the remote before west update.
        text = (TEMPLATE / "README.md").read_text().split("\n## Start a product\n", 1)[1].split("```sh", 1)[0]
        remote = re.search(r"url-base: (\S+)", (TEMPLATE / "west.yml").read_text()).group(1)
        self.assertIn(f"`{remote}`", text)
        self.assertIn("`url-base`", text)

    def test_the_readme_states_the_decisions_of_the_template(self):
        text = (TEMPLATE / "README.md").read_text()
        for phrase in ("full commit SHA", "template-revision", "never reach a copy", "criteria 19 and 38",
                       "through the import of Crux's manifest", "CONFIG_FAKE_ENTROPY_NATIVE_SIM",
                       "CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG", "-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON",
                       "*Standard*", "*Project-specific workaround*", "*documented but optional*"):
            with self.subTest(phrase=phrase):
                self.assertIn(phrase, text)

    def test_the_signed_build_is_a_sysbuild_build_of_the_board_with_the_products_key(self):
        steps = readme_block("Build a signed image")
        self.assertEqual("west build --sysbuild -b 'mimxrt1060_evk@B//qspi' -d product-x/build/signed product-x/app -- \\",
                         steps[0])
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", "\n".join(steps))
        section = (TEMPLATE / "README.md").read_text().split("\n## Build a signed image\n", 1)[1].split("\n## ", 1)[0]
        for words in ("-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE", "published development key", "never program",
                      "native_sim", "app/sysbuild.conf", "app/sysbuild/mcuboot.conf", "app/sysbuild/mcuboot.overlay",
                      "zephyr.signed.bin"):
            with self.subTest(words=words):
                self.assertIn(words, section)

    def test_the_signed_build_states_its_board_limit(self):
        section = (TEMPLATE / "README.md").read_text().split("\n## Build a signed image\n", 1)[1].split("\n## ", 1)[0]
        for words in ("Build only", "no board has booted, loaded or reverted these images",
                      "only with the development key", "Not verified"):
            with self.subTest(words=words):
                self.assertIn(words, section)

    def test_the_update_mode_is_labelled_documented_but_optional_not_a_decision(self):
        # docs/boot-composition.md: the update mode is not an adopted decision.
        row = next(line for line in (TEMPLATE / "README.md").read_text().splitlines()
                   if line.startswith("| RAM load with revert and ECDSA P-256 |"))
        cell = row.split("|")[2]
        self.assertTrue(cell.strip().startswith("*Documented but optional*"), cell)
        self.assertNotIn("Decision", cell)
        for words in ("share/sysbuild/images/bootloader/Kconfig", "boot composition", "not an adopted"):
            with self.subTest(words=words):
                self.assertIn(words, cell)

    def test_the_build_commands_name_both_boards(self):
        steps = readme_block("Start a product")
        text = (TEMPLATE / "README.md").read_text()
        self.assertIn("west build -b native_sim/native/64", text)
        self.assertIn("west build -b 'mimxrt1060_evk@B//qspi'", text)
        self.assertNotIn("west build", "\n".join(steps))


if __name__ == "__main__":
    unittest.main()
