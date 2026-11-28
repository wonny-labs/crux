"""SEGGER RTT is a development facility: only an image marked CONFIG_CRUX_DEVELOPMENT_IMAGE may use it.

The same table of images goes through the .config check in scripts/check-release-rtt.py and the
configuration rule in cmake/CruxDevelopmentRtt.cmake. The recorded configurations of real release
images pass the check. The Crux snippets crux-rtt-log and crux-rtt-shell mark the image and keep log and
shell on separate RTT channels. Nothing here needs Zephyr, west or a board.
"""
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-release-rtt.py"
RULE = runpy.run_path(str(SCRIPT))
SNIPPETS = REPO / "zephyr/snippets"
GUIDE = REPO / "docs/rtt-development-console.md"

# Each row is what an image sets, and whether the rule accepts it.
IMAGES = {
    "release_plain": (["CRUX_MODULE"], True),
    "release_with_serial_shell": (["CRUX_MODULE", "SHELL", "SHELL_BACKEND_SERIAL"], True),
    "release_with_rtt": (["CRUX_MODULE", "USE_SEGGER_RTT"], False),
    "release_with_rtt_log": (["CRUX_MODULE", "USE_SEGGER_RTT", "LOG", "LOG_BACKEND_RTT"], False),
    "release_with_rtt_shell": (["CRUX_MODULE", "USE_SEGGER_RTT", "SHELL", "SHELL_BACKEND_RTT", "RTT_CONSOLE"],
                               False),
    "release_with_rtt_tracing": (["CRUX_MODULE", "USE_SEGGER_RTT", "TRACING", "SEGGER_SYSTEMVIEW"], False),
    "development_plain": (["CRUX_MODULE", "CRUX_DEVELOPMENT_IMAGE"], True),
    "development_with_rtt_log": (["CRUX_MODULE", "CRUX_DEVELOPMENT_IMAGE", "USE_SEGGER_RTT", "LOG",
                                  "LOG_BACKEND_RTT"], True),
    "development_with_rtt_shell": (["CRUX_MODULE", "CRUX_DEVELOPMENT_IMAGE", "USE_SEGGER_RTT", "SHELL",
                                    "SHELL_BACKEND_RTT", "RTT_CONSOLE"], True),
    # CMake reads a value of exactly CACHE as a keyword of set(); real Zephyr images set CONFIG_CACHE.
    "release_with_symbols_named_like_cmake_keywords": (["CRUX_MODULE", "CACHE", "PARENT_SCOPE", "ENV"], True),
    # A symbol that only depends on USE_SEGGER_RTT cannot be set without it, but the check names it anyway.
    "release_with_stray_rtt_backend": (["CRUX_MODULE", "LOG_BACKEND_RTT"], False),
}

# Recorded .config files of images that are not marked development.
RELEASE_CONFIGS = (
    "tests/build/fixtures/s2-controller/s2.config",
    "docs/evidence/mbedtls-pin-move-416/mbed-https-image-full.config",
    "docs/evidence/rt1060-management-image-feasibility/integrated-vehicle/config.txt",
)


def dot_config(symbols):
    lines = ["# Generated for a test", "# CONFIG_USE_SEGGER_RTT is not set", 'CONFIG_BOARD="fixture"']
    lines += [f"CONFIG_{symbol}=y" for symbol in symbols]
    return "\n".join(lines) + "\n"


def run_check(*arguments):
    return subprocess.run(["python3", str(SCRIPT), *arguments], check=False, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)


class ConfigCheck(unittest.TestCase):
    def test_every_row(self):
        for name, (symbols, accepted) in IMAGES.items():
            with self.subTest(image=name):
                errors = RULE["config_errors"](RULE["read_config"](dot_config(symbols)))
                self.assertEqual(not errors, accepted, errors)

    def test_a_refusal_names_the_symbol_and_the_mark(self):
        errors = RULE["config_errors"](RULE["read_config"](dot_config(["USE_SEGGER_RTT", "LOG_BACKEND_RTT"])))
        text = "\n".join(errors)
        self.assertIn("CONFIG_USE_SEGGER_RTT", text)
        self.assertIn("CONFIG_LOG_BACKEND_RTT", text)
        self.assertIn("CONFIG_CRUX_DEVELOPMENT_IMAGE", text)

    def test_a_symbol_that_is_not_set_or_set_to_n_does_not_count(self):
        settings = RULE["read_config"]("CONFIG_CRUX_MODULE=y\n# CONFIG_USE_SEGGER_RTT is not set\n"
                                       "CONFIG_LOG_BACKEND_RTT=n\n")
        self.assertEqual(RULE["config_errors"](settings), [])

    def test_an_empty_config_is_refused(self):
        for text in ("", "# CONFIG_USE_SEGGER_RTT is not set\n"):
            with self.subTest(text=text):
                errors = RULE["config_errors"](RULE["read_config"](text))
                self.assertTrue(any("no settings" in error for error in errors), errors)

    def test_recorded_release_images_have_no_rtt(self):
        for relative in RELEASE_CONFIGS:
            with self.subTest(config=relative):
                text = (REPO / relative).read_text(encoding="utf-8")
                self.assertNotIn("CONFIG_CRUX_DEVELOPMENT_IMAGE=y", text)
                result = run_check("--config", str(REPO / relative))
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_the_command_reports_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / ".config"
            for symbols, code in ((["CRUX_MODULE"], 0), (["CRUX_MODULE", "USE_SEGGER_RTT"], 1)):
                config.write_text(dot_config(symbols), encoding="utf-8")
                result = run_check("--config", str(config))
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)
            config.write_text(dot_config(["CRUX_MODULE", "USE_SEGGER_RTT"]), encoding="utf-8")
            result = run_check("--config", str(config))
            self.assertIn("CONFIG_USE_SEGGER_RTT", result.stderr)
            self.assertEqual(result.stdout, "")
            config.write_text("", encoding="utf-8")
            self.assertEqual(run_check("--config", str(config)).returncode, 1)
            result = run_check("--config", str(Path(directory) / "missing"))
            self.assertEqual(result.returncode, 1)
            self.assertNotIn("Traceback", result.stderr)


NM_RELEASE = """\
60002000 T main
60002100 T z_cstart
80001000 D crux_cli_builtin_commands
"""
NM_WITH_RTT = NM_RELEASE + "80002000 B _SEGGER_RTT\n"


class ImageCheck(unittest.TestCase):
    def errors(self, text):
        return RULE["image_errors"](RULE["read_symbols"](text))

    def test_an_image_without_the_control_block_passes(self):
        self.assertEqual(self.errors(NM_RELEASE), [])

    def test_the_rtt_control_block_fails(self):
        errors = self.errors(NM_WITH_RTT)
        self.assertTrue(any("_SEGGER_RTT" in error for error in errors), errors)

    def test_an_undefined_reference_does_not_count(self):
        self.assertEqual(self.errors(NM_RELEASE + "         U _SEGGER_RTT\n"), [])

    def test_a_listing_without_the_kernel_entry_fails(self):
        # A stripped image or an empty listing would otherwise pass having shown nothing.
        for text in ("", "60002000 T main\n"):
            with self.subTest(text=text):
                errors = self.errors(text)
                self.assertTrue(any("z_cstart" in error for error in errors), errors)

    def test_the_command_reads_a_listing(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / ".config"
            config.write_text(dot_config(["CRUX_MODULE"]), encoding="utf-8")
            listing = Path(directory) / "nm.txt"
            for text, code in ((NM_RELEASE, 0), (NM_WITH_RTT, 1)):
                listing.write_text(text, encoding="utf-8")
                result = run_check("--config", str(config), "--nm-output", str(listing))
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)

    def test_a_development_image_is_not_inspected(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / ".config"
            config.write_text(dot_config(["CRUX_MODULE", "CRUX_DEVELOPMENT_IMAGE", "USE_SEGGER_RTT"]),
                              encoding="utf-8")
            listing = Path(directory) / "nm.txt"
            listing.write_text(NM_WITH_RTT, encoding="utf-8")
            result = run_check("--config", str(config), "--nm-output", str(listing))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    @unittest.skipUnless(shutil.which("cc") and shutil.which("nm"), "requires a C compiler and nm")
    @unittest.skipIf(sys.platform == "darwin", "Mach-O adds a leading underscore to every C symbol")
    def test_a_real_object(self):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory) / ".config"
            config.write_text(dot_config(["CRUX_MODULE"]), encoding="utf-8")
            for name, source, code in (
                    ("release", "void z_cstart(void) {}\n", 0),
                    ("rtt", "void z_cstart(void) {}\nchar _SEGGER_RTT[64];\n", 1)):
                c_file = Path(directory) / f"{name}.c"
                c_file.write_text(source, encoding="utf-8")
                obj = Path(directory) / f"{name}.o"
                subprocess.run(["cc", "-c", str(c_file), "-o", str(obj)], check=True)
                result = run_check("--config", str(config), "--elf", str(obj))
                self.assertEqual(result.returncode, code, result.stdout + result.stderr)


@unittest.skipUnless(shutil.which("cmake"), "requires CMake")
class ConfigurationRule(unittest.TestCase):
    def test_every_row(self):
        """Runs the rule in script mode, with variables set as Zephyr's Kconfig import sets them."""
        rule = REPO / "cmake/CruxDevelopmentRtt.cmake"
        with tempfile.TemporaryDirectory() as directory:
            script = Path(directory) / "case.cmake"
            for name, (symbols, accepted) in IMAGES.items():
                with self.subTest(image=name):
                    lines = [f"set(CONFIG_{symbol} y)" for symbol in symbols]
                    lines += [f'include("{rule}")', "crux_check_development_rtt()"]
                    script.write_text("\n".join(lines) + "\n", encoding="utf-8")
                    result = subprocess.run(["cmake", "-P", str(script)], check=False, text=True,
                                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                    self.assertEqual(result.returncode == 0, accepted, result.stdout)
                    if not accepted:
                        self.assertIn("CONFIG_CRUX_DEVELOPMENT_IMAGE", result.stdout)

    def test_the_module_applies_the_rule(self):
        text = (REPO / "zephyr/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("cmake/CruxDevelopmentRtt.cmake", text)
        self.assertIn("crux_check_development_rtt()", text)


def snippet_settings(name):
    folder = SNIPPETS / name
    meta = (folder / "snippet.yml").read_text(encoding="utf-8")
    self_name = re.search(r"^name:\s*(\S+)", meta, re.M).group(1)
    conf = re.search(r"EXTRA_CONF_FILE:\s*(\S+)", meta).group(1)
    return self_name, RULE["read_config"]((folder / conf).read_text(encoding="utf-8"))


class Snippets(unittest.TestCase):
    def test_the_module_publishes_its_snippets(self):
        text = (REPO / "zephyr/module.yml").read_text(encoding="utf-8")
        self.assertRegex(text, r"(?m)^\s+snippet_root:\s*zephyr\s*$")

    def test_each_snippet_marks_the_image_and_passes_the_rule(self):
        for name in ("crux-rtt-log", "crux-rtt-shell"):
            with self.subTest(snippet=name):
                self_name, settings = snippet_settings(name)
                self.assertEqual(self_name, name)
                self.assertEqual(settings.get("CRUX_DEVELOPMENT_IMAGE"), "y")
                self.assertEqual(settings.get("USE_SEGGER_RTT"), "y")
                self.assertEqual(RULE["config_errors"](dict(settings, CRUX_MODULE="y")), [])

    def test_log_and_shell_use_separate_channels(self):
        # Zephyr's shell_rtt.c refuses the same channel with a BUILD_ASSERT; the snippets never meet it.
        _, log = snippet_settings("crux-rtt-log")
        _, shell = snippet_settings("crux-rtt-shell")
        self.assertEqual(log.get("LOG_BACKEND_RTT"), "y")
        self.assertEqual(shell.get("SHELL_BACKEND_RTT"), "y")
        self.assertEqual(log.get("LOG_BACKEND_RTT_BUFFER"), "0")
        self.assertEqual(shell.get("SHELL_BACKEND_RTT_BUFFER"), "1")
        # Log text goes to the log channel only, not again to the shell.
        self.assertEqual(shell.get("SHELL_RTT_INIT_LOG_LEVEL_NONE"), "y")


class Manifest(unittest.TestCase):
    def test_segger_is_an_optional_project(self):
        text = (REPO / "west.yml").read_text(encoding="utf-8")
        block = re.search(r"(?ms)^    - name: segger\n(.*?)(?=^    - name: |^  self:)", text)
        self.assertIsNotNone(block, "west.yml has no segger project")
        self.assertRegex(block.group(1), r"revision: [0-9a-f]{40}")
        self.assertIn("path: modules/debug/segger", block.group(1))
        self.assertIn("- crux-rtt", block.group(1))
        self.assertRegex(text, r"group-filter: \[[^\]]*-crux-rtt[^\]]*\]")


class Guide(unittest.TestCase):
    def test_the_guide_gives_the_steps(self):
        text = GUIDE.read_text(encoding="utf-8")
        for needle in ("-S crux-rtt-log", "-S crux-rtt-shell", "+crux-rtt", "west update segger",
                       "west rtt", "--rtt-channel 1", "scripts/check-release-rtt.py", "CRUX_DEVELOPMENT_IMAGE",
                       "-r jlink"):
            self.assertIn(needle, text)

    def test_the_index_and_the_board_route_link_the_guide(self):
        for page in ("docs/README.md", "docs/board-jlink-usbipd.md"):
            self.assertIn("rtt-development-console.md", (REPO / page).read_text(encoding="utf-8"), page)


if __name__ == "__main__":
    unittest.main()
