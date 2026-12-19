"""Argument handling of scripts/build-debug-target.sh, with a stand-in west."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
FRAGMENT = REPO / "scripts/debug-optimizations.conf"

# Answers "west config build.board" from FAKE_WEST_BOARD, as west does: the value, or nothing and
# exit 1 when it is not set. Otherwise records its arguments, then makes the ELF that the script
# expects, or fails when told to.
FAKE_WEST = """#!/bin/sh
if [ "$1" = config ]; then
    [ -n "${FAKE_WEST_BOARD:-}" ] || exit 1
    printf '%s\\n' "$FAKE_WEST_BOARD"
    exit 0
fi
printf '%s\\n' "$@" > "$FAKE_WEST_LOG"
if [ -n "${FAKE_WEST_FAIL:-}" ]; then exit 37; fi
while [ $# -gt 0 ]; do
    if [ "$1" = "-d" ]; then mkdir -p "$2/zephyr" && : > "$2/zephyr/zephyr.elf" && : > "$2/compile_commands.json"; fi
    shift
done
"""


class DebugTargetTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name).resolve()
        self.workspace = root / "workspace"
        self.repo = self.workspace / "repo"
        (self.workspace / ".west").mkdir(parents=True)
        (self.workspace / ".west/config").write_text("")
        (self.workspace / "zephyr").mkdir()
        (self.workspace / "zephyr/zephyr-env.sh").write_text("")
        for application in ("samples/time/shell/zephyr", "samples/hello_crux/zephyr",
                            "samples/boards/nxp/mimxrt1060_evk/sd_card_file"):
            (self.repo / application).mkdir(parents=True)
            (self.repo / application / "CMakeLists.txt").write_text("")
        (self.repo / "scripts/lib").mkdir(parents=True)
        for name in ("build-debug-target.sh", "select-clangd-database.sh", "debug-optimizations.conf",
                     "lib/board.sh"):
            (self.repo / "scripts" / name).write_text((REPO / "scripts" / name).read_text())
            (self.repo / "scripts" / name).chmod(0o755)
        subprocess.check_call(["git", "-C", str(self.repo), "init", "-q"])
        self.bin = root / "bin"
        self.bin.mkdir()
        west = self.bin / "west"
        west.write_text(FAKE_WEST)
        west.chmod(0o755)
        self.log = root / "west.log"

    def run_script(self, *arguments, **extra_environment):
        # CI jobs set CRUX_BOARD_TARGET; a test sets it, or west's build.board, only when it means to.
        inherited = {key: value for key, value in os.environ.items()
                     if key not in ("CRUX_BOARD_TARGET", "FAKE_WEST_BOARD")}
        environment = dict(inherited, CRUX_WORKSPACE=str(self.workspace),
                           PATH=f"{self.bin}:{os.environ['PATH']}", FAKE_WEST_LOG=str(self.log),
                           **extra_environment)
        return subprocess.run(["bash", str(self.repo / "scripts/build-debug-target.sh"), *arguments],
                              cwd=self.repo, env=environment, capture_output=True, text=True)

    def west_arguments(self):
        return self.log.read_text().splitlines()

    def test_default_is_the_time_sample_in_the_unchanged_build_directory(self):
        result = self.run_script("mimxrt1060_evk@B//qspi")
        self.assertEqual(result.returncode, 0, result.stderr)
        arguments = self.west_arguments()
        self.assertEqual(arguments[arguments.index("-d") + 1],
                         str(self.repo / "build/zephyr/mimxrt1060_evk_B_qspi"))
        self.assertIn(str(self.repo / "samples/time/shell/zephyr"), arguments)
        self.assertFalse(any("EXTRA_CONF_FILE" in argument for argument in arguments))

    def test_application_path_selects_the_application_and_its_own_directory(self):
        result = self.run_script("mimxrt1060_evk@B//qspi", "--app",
                                 "samples/boards/nxp/mimxrt1060_evk/sd_card_file")
        self.assertEqual(result.returncode, 0, result.stderr)
        arguments = self.west_arguments()
        self.assertEqual(arguments[arguments.index("-d") + 1],
                         str(self.repo / "build/zephyr"
                             / "mimxrt1060_evk_B_qspi--samples_boards_nxp_mimxrt1060_evk_sd_card_file"))
        self.assertIn(str(self.repo / "samples/boards/nxp/mimxrt1060_evk/sd_card_file"), arguments)
        self.assertNotIn(str(self.repo / "samples/time/shell/zephyr"), arguments)

    def test_debug_optimizations_adds_the_fragment_and_a_separate_directory(self):
        result = self.run_script("mimxrt1060_evk@B//qspi", "--debug-optimizations")
        self.assertEqual(result.returncode, 0, result.stderr)
        arguments = self.west_arguments()
        self.assertEqual(arguments[arguments.index("-d") + 1],
                         str(self.repo / "build/zephyr/mimxrt1060_evk_B_qspi--og"))
        self.assertIn(f"-DEXTRA_CONF_FILE={self.repo / 'scripts/debug-optimizations.conf'}", arguments)

    def test_application_and_debug_optimizations_combine(self):
        result = self.run_script("mimxrt1060_evk@B//qspi", "--app", "samples/time/shell/zephyr",
                                 "--debug-optimizations")
        self.assertEqual(result.returncode, 0, result.stderr)
        arguments = self.west_arguments()
        self.assertEqual(arguments[arguments.index("-d") + 1],
                         str(self.repo / "build/zephyr/mimxrt1060_evk_B_qspi--samples_time_shell_zephyr--og"))

    def test_an_existing_build_directory_is_not_reconfigured(self):
        directory = self.repo / "build/zephyr/mimxrt1060_evk_B_qspi--og"
        directory.mkdir(parents=True)
        (directory / "build.ninja").write_text("")
        result = self.run_script("mimxrt1060_evk@B//qspi", "--debug-optimizations")
        self.assertEqual(result.returncode, 0, result.stderr)
        arguments = self.west_arguments()
        self.assertNotIn("--", arguments)
        self.assertFalse(any("EXTRA_CONF_FILE" in argument for argument in arguments))

    def test_rejects_bad_arguments_without_building(self):
        for arguments in (("",), ("board", "--unknown"), ("board", "--app"),
                          ("board", "--app", "samples/missing"), ("--clean", "board")):
            with self.subTest(arguments=arguments):
                result = self.run_script(*arguments)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertFalse(self.log.exists())

    def test_rejects_a_board_that_is_not_a_board_target_without_building(self):
        # The board names a folder below build/zephyr, so it must be board[@revision][/qualifiers],
        # and not the name of the current build link.
        for board in (".", "..", "../linux", ".hidden", "a b", "current"):
            with self.subTest(board=board):
                result = self.run_script(board)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertFalse(self.log.exists())
                result = self.run_script(CRUX_BOARD_TARGET=board)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertFalse(self.log.exists())

    def built_board(self):
        arguments = self.west_arguments()
        return arguments[arguments.index("-b") + 1], arguments[arguments.index("-d") + 1]

    def test_without_a_board_argument_it_builds_the_board_of_west_config(self):
        # The developer's own choice: west config build.board (Zephyr, "Setting a Default Board").
        result = self.run_script("--app", "samples/hello_crux/zephyr",
                                 FAKE_WEST_BOARD="mimxrt1180_evk/mimxrt1189/cm33")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.built_board(),
                         ("mimxrt1180_evk/mimxrt1189/cm33", str(self.repo / "build/zephyr"
                          / "mimxrt1180_evk_mimxrt1189_cm33--samples_hello_crux_zephyr")))

    def test_without_any_board_choice_it_builds_the_default_board(self):
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.built_board(),
                         ("mimxrt1060_evk@B//qspi", str(self.repo / "build/zephyr/mimxrt1060_evk_B_qspi")))

    def test_crux_board_target_wins_over_west_config(self):
        # The same order as scripts/framework/build-board.sh, so both sets of VS Code tasks agree.
        result = self.run_script(CRUX_BOARD_TARGET="mimxrt1170_evk@A/mimxrt1176/cm7",
                                 FAKE_WEST_BOARD="mimxrt1180_evk/mimxrt1189/cm33")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.built_board()[0], "mimxrt1170_evk@A/mimxrt1176/cm7")

    def test_the_board_argument_wins_over_every_other_choice(self):
        result = self.run_script("mimxrt1060_evk@B//qspi", CRUX_BOARD_TARGET="mimxrt1170_evk@A/mimxrt1176/cm7",
                                 FAKE_WEST_BOARD="mimxrt1180_evk/mimxrt1189/cm33")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.built_board()[0], "mimxrt1060_evk@B//qspi")

    def current_link(self):
        return self.repo / "build/zephyr/current"

    def test_each_successful_build_points_the_current_link_at_its_directory(self):
        # The VS Code profiles debug the ELF behind this link, so they follow the last build.
        link = self.current_link()
        result = self.run_script("mimxrt1060_evk@B//qspi")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(link.is_symlink())
        self.assertEqual(os.readlink(link), "mimxrt1060_evk_B_qspi")
        self.assertIn(f"Current build link:   {link}", result.stdout)

        result = self.run_script("mimxrt1060_evk@B//qspi", "--app", "samples/hello_crux/zephyr")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(os.readlink(link), "mimxrt1060_evk_B_qspi--samples_hello_crux_zephyr")
        self.assertTrue((link / "zephyr/zephyr.elf").is_file())
        self.assertEqual(sorted(path.name for path in link.parent.iterdir()),
                         ["current", "mimxrt1060_evk_B_qspi",
                          "mimxrt1060_evk_B_qspi--samples_hello_crux_zephyr"])

        # One link for every board: a build of another board moves it there.
        result = self.run_script("mimxrt1180_evk/mimxrt1189/cm33")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(os.readlink(link), "mimxrt1180_evk_mimxrt1189_cm33")

    def make_build_tree(self):
        zephyr = self.repo / "build/zephyr"
        for name in ("mimxrt1060_evk_B_qspi", "mimxrt1060_evk_B_qspi--samples_hello_crux_zephyr",
                     "mimxrt1060_evk_B_qspi--samples_hello_crux_zephyr--og", "networking-evkb",
                     "mimxrt1060_evk_B_qspi_other", "mimxrt1180_evk_mimxrt1189_cm33"):
            (zephyr / name / "zephyr").mkdir(parents=True)
            (zephyr / name / "zephyr/zephyr.elf").write_text("elf")
        # The link that this script wrote before the board became a west config choice.
        (zephyr / "mimxrt1060_evk_B_qspi--current").symlink_to("mimxrt1060_evk_B_qspi")
        for name in ("native_sim/zephyr", "linux/debug", "hello_crux_evkb"):
            (self.repo / "build" / name).mkdir(parents=True)
        return zephyr

    def test_clean_removes_only_the_debug_builds_of_the_board_and_the_link_into_them(self):
        zephyr = self.make_build_tree()
        self.current_link().symlink_to("mimxrt1060_evk_B_qspi--samples_hello_crux_zephyr")
        result = self.run_script("mimxrt1060_evk@B//qspi", "--clean")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sorted(p.name for p in zephyr.iterdir()),
                         ["mimxrt1060_evk_B_qspi_other", "mimxrt1180_evk_mimxrt1189_cm33", "networking-evkb"])
        for name in ("native_sim/zephyr", "linux/debug", "hello_crux_evkb"):
            self.assertTrue((self.repo / "build" / name).is_dir(), name)
        self.assertFalse(self.log.exists())
        # Nothing left to clean is not an error.
        self.assertEqual(self.run_script("mimxrt1060_evk@B//qspi", "--clean").returncode, 0)

    def test_clean_keeps_the_link_into_the_builds_of_another_board(self):
        self.make_build_tree()
        self.current_link().symlink_to("mimxrt1180_evk_mimxrt1189_cm33")
        result = self.run_script("--clean", FAKE_WEST_BOARD="mimxrt1060_evk@B//qspi")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(os.readlink(self.current_link()), "mimxrt1180_evk_mimxrt1189_cm33")
        self.assertFalse((self.repo / "build/zephyr/mimxrt1060_evk_B_qspi").exists())

    def test_clean_takes_the_board_of_west_config(self):
        zephyr = self.make_build_tree()
        result = self.run_script("--clean", FAKE_WEST_BOARD="mimxrt1180_evk/mimxrt1189/cm33")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((zephyr / "mimxrt1180_evk_mimxrt1189_cm33").exists())
        self.assertTrue((zephyr / "mimxrt1060_evk_B_qspi").is_dir())

    def test_clean_refuses_a_board_that_leaves_its_build_directory_and_removes_nothing(self):
        for board in (".", "..", "../linux", ".hidden", "a b", "current"):
            with self.subTest(board=board):
                self.make_build_tree()
                self.current_link().symlink_to("mimxrt1060_evk_B_qspi")
                before = sorted(str(p.relative_to(self.repo)) for p in (self.repo / "build").rglob("*"))
                result = self.run_script("--clean", FAKE_WEST_BOARD=board)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertEqual(sorted(str(p.relative_to(self.repo)) for p in (self.repo / "build").rglob("*")),
                                 before)
                shutil.rmtree(self.repo / "build")

    def test_a_failed_build_leaves_the_previous_link(self):
        link = self.current_link()
        self.assertEqual(self.run_script("mimxrt1060_evk@B//qspi").returncode, 0)
        result = self.run_script("mimxrt1060_evk@B//qspi", "--app", "samples/hello_crux/zephyr",
                                 FAKE_WEST_FAIL="1")
        self.assertEqual(result.returncode, 37, result.stderr)
        self.assertEqual(os.readlink(link), "mimxrt1060_evk_B_qspi")
        self.assertNotIn("Current build link", result.stdout)

    def test_a_build_without_an_elf_leaves_the_previous_link(self):
        link = self.current_link()
        self.assertEqual(self.run_script("mimxrt1060_evk@B//qspi").returncode, 0)
        # This west makes the compilation database but no ELF.
        (self.bin / "west").write_text(FAKE_WEST.replace(' && : > "$2/zephyr/zephyr.elf"', ""))
        result = self.run_script("mimxrt1060_evk@B//qspi", "--debug-optimizations")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(os.readlink(link), "mimxrt1060_evk_B_qspi")

    def test_vs_code_profiles_debug_the_elf_behind_the_printed_link(self):
        result = self.run_script("mimxrt1060_evk@B//qspi")
        self.assertEqual(result.returncode, 0, result.stderr)
        printed = next(line.split(":", 1)[1].strip() for line in result.stdout.splitlines()
                       if line.startswith("Current build link:"))
        relative = Path(printed).relative_to(self.repo).as_posix()
        expected = f"${{workspaceFolder}}/{relative}/zephyr/zephyr.elf"
        # The Framework image profiles debug the build of scripts/framework/build-board.sh, not of this
        # script; tests/framework/tooling/test_vscode_board.py checks them.
        configurations = [c for c in json.loads((REPO / ".vscode/launch.json").read_text())["configurations"]
                          if c["type"] == "cortex-debug" and not c["name"].startswith("Framework image: ")]
        labels = {task["label"] for task in json.loads((REPO / ".vscode/tasks.json").read_text())["tasks"]}
        # The link has one name for every board, so the profiles name no board.
        self.assertEqual([c["name"] for c in configurations],
                         ["Board: Debug", "Board: Attach", "Board: Attach (external)"])
        for configuration in configurations:
            with self.subTest(profile=configuration["name"]):
                self.assertEqual(configuration["executable"], expected)
                if "preLaunchTask" in configuration:
                    self.assertIn(configuration["preLaunchTask"], labels)

    def test_fragment_sets_only_the_optimisation_level(self):
        lines = [line for line in FRAGMENT.read_text().splitlines() if line and not line.startswith("#")]
        self.assertEqual(lines, ["CONFIG_DEBUG_OPTIMIZATIONS=y"])


if __name__ == "__main__":
    unittest.main()
