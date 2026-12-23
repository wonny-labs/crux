# SPDX-License-Identifier: Apache-2.0
"""CONFIG_CRUX_ACCESS takes the PSA Crypto provider of either profile, with its locks.

Access, the credential store and their PSA ports are provider-neutral (docs/psa-crypto-qualification.md). The
module accepts the Mbed profile, with the core locks of CONFIG_CRUX_PSA_THREADING (test_psa_threading_provider.py),
and wolfPSA, whose own lock serialises its key store. wolfPSA's lock works only on a multi-threaded wolfCrypt.
Two checks refuse the other images, and neither needs a Zephyr workspace here:

- zephyr/access_psa_profile.cmake reads the Kconfig values. These cases run it in CMake's script mode.
- zephyr/access_psa_lock.cmake compiles zephyr/access_psa_lock_check.c in the wolfCrypt and the wolfPSA library, where
  the preprocessor sees SINGLE_THREADED whatever defined it. These cases build it in a small project that stands in
  for Zephyr and the two modules.

tests/native/access_wolfpsa builds and runs a wolfPSA image.
"""
import contextlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
PROFILE = REPO / "zephyr/access_psa_profile.cmake"
LOCK = REPO / "zephyr/access_psa_lock.cmake"
LOCK_CHECK = REPO / "zephyr/access_psa_lock_check.c"
MODULE_CMAKE = (REPO / "zephyr/CMakeLists.txt").read_text()

MBED = {"CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS": "y"}
WOLF = {
    "CONFIG_PSA_CRYPTO_PROVIDER_CUSTOM": "y",
    "CONFIG_WOLFPSA": "y",
    "CONFIG_WOLFPSA_THREAD_SAFE": "y",
    "CONFIG_WOLFSSL": "y",
    "CONFIG_WOLFSSL_BUILTIN": "y",
}


def without(settings, name):
    return {key: value for key, value in settings.items() if key != name}


def decide(settings):
    """Run crux_access_psa_profile() with these Kconfig values; return (exit code, profile, stderr)."""
    with tempfile.TemporaryDirectory() as folder:
        script = Path(folder) / "decide.cmake"
        lines = [f'set({name} "{value}")' for name, value in settings.items()]
        lines += [f'include("{PROFILE.as_posix()}")', "crux_access_psa_profile(profile)",
                  'message(STATUS "profile=${profile}")']
        script.write_text("\n".join(lines) + "\n")
        result = subprocess.run(["cmake", "-P", str(script)], capture_output=True, text=True, check=False)
    found = re.search(r"profile=(\w*)", result.stdout)
    return result.returncode, found.group(1) if found else None, result.stderr


def access_block():
    match = re.search(r"\nif\(CONFIG_CRUX_ACCESS\)\n(.*?)\nendif\(\)", MODULE_CMAKE, re.DOTALL)
    assert match, "no if(CONFIG_CRUX_ACCESS) block"
    return match.group(1)


class ProviderDecision(unittest.TestCase):
    def assert_refused(self, settings, *names):
        code, profile, stderr = decide(settings)
        self.assertNotEqual(code, 0, f"accepted as {profile}")
        text = " ".join(stderr.split())
        self.assertIn("CONFIG_CRUX_ACCESS", text)
        for name in names:
            self.assertIn(name, text)

    def test_the_mbed_profile_is_mbed(self):
        self.assertEqual(decide(MBED)[:2], (0, "mbed"))

    def test_wolfpsa_with_its_lock_on_a_threaded_wolfcrypt_is_wolf(self):
        self.assertEqual(decide(WOLF)[:2], (0, "wolf"))
        self.assertEqual(decide(dict(WOLF, CONFIG_WOLFSSL_SINGLE_THREADED=""))[:2], (0, "wolf"))

    def test_no_provider_is_refused_naming_both_profiles(self):
        self.assert_refused({}, "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS", "CONFIG_WOLFPSA")

    def test_a_custom_provider_that_is_not_wolfpsa_is_refused(self):
        self.assert_refused(without(WOLF, "CONFIG_WOLFPSA"), "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS",
                            "CONFIG_WOLFPSA")

    def test_wolfpsa_without_its_lock_is_refused(self):
        self.assert_refused(without(WOLF, "CONFIG_WOLFPSA_THREAD_SAFE"), "CONFIG_WOLFPSA_THREAD_SAFE=y")

    def test_wolfpsa_on_a_single_threaded_wolfcrypt_is_refused(self):
        self.assert_refused(dict(WOLF, CONFIG_WOLFSSL_SINGLE_THREADED="y"), "CONFIG_WOLFSSL_SINGLE_THREADED")

    def test_wolfpsa_with_a_wolfssl_settings_file_is_refused(self):
        self.assert_refused(dict(WOLF, CONFIG_WOLFSSL_HAS_SETTINGS_FILE="y", CONFIG_WOLFSSL_SETTINGS_FILE="mine.h"),
                            "CONFIG_WOLFSSL_SETTINGS_FILE")

    def test_a_settings_file_name_alone_is_refused(self):
        # CONFIG_WOLFSSL_HAS_SETTINGS_FILE is a promptless symbol of the wolfSSL module that follows the file's name.
        # The refusal must not rest on it alone.
        self.assert_refused(dict(WOLF, CONFIG_WOLFSSL_SETTINGS_FILE="mine.h"), "CONFIG_WOLFSSL_SETTINGS_FILE")
        self.assertEqual(decide(dict(WOLF, CONFIG_WOLFSSL_SETTINGS_FILE=""))[:2], (0, "wolf"))

    def test_wolfpsa_on_an_external_wolfssl_library_is_refused(self):
        self.assert_refused(dict(without(WOLF, "CONFIG_WOLFSSL_BUILTIN"), CONFIG_WOLFSSL_LIBRARY="y"),
                            "CONFIG_WOLFSSL_BUILTIN")


# A stand-in for Zephyr and the two wolf modules: the interface library that every library links, the list of
# libraries, and the two libraries with the source names of the real ones. The Crux call comes first, because Zephyr
# may process the wolf modules after Crux. route.cmake is the end of the application's own CMakeLists.txt.
STAND_IN = {
    "CMakeLists.txt": """cmake_minimum_required(VERSION 3.20)
project(lock_check LANGUAGES C)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_library(zephyr_interface INTERFACE)
target_compile_options(zephyr_interface INTERFACE "SHELL:-imacros ${CMAKE_SOURCE_DIR}/autoconf.h")
function(stand_in_library name)
    add_library(${name} STATIC ${ARGN})
    target_link_libraries(${name} PRIVATE zephyr_interface)
    set_property(GLOBAL APPEND PROPERTY ZEPHYR_LIBS ${name})
endfunction()
include("${LOCK}")
crux_access_psa_lock_check()
add_subdirectory(other)
add_subdirectory(wolfssl)
add_subdirectory(wolfpsa)
include("${CMAKE_SOURCE_DIR}/route.cmake")
""",
    "autoconf.h": "#define CONFIG_WOLFPSA_THREAD_SAFE 1\n",
    "other/CMakeLists.txt": "stand_in_library(other other.c)\n",
    "other/other.c": "int other;\n",
    "wolfssl/CMakeLists.txt": """add_library(wolfSSL INTERFACE)
target_include_directories(wolfSSL INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
stand_in_library(wolfcrypt_objects "${CMAKE_CURRENT_SOURCE_DIR}/wolfcrypt/src/wc_port.c")
target_link_libraries(wolfcrypt_objects PRIVATE wolfSSL)
""",
    "wolfssl/wolfcrypt/src/wc_port.c": "#include <wolfssl/wolfcrypt/settings.h>\nint wc_port;\n",
    "wolfssl/wolfssl/wolfcrypt/settings.h": "#ifdef STAND_IN_SETTINGS_FILE\n#include STAND_IN_SETTINGS_FILE\n#endif\n",
    "wolfssl/mine.h": "#define SINGLE_THREADED\n",
    "wolfpsa/CMakeLists.txt": """stand_in_library(wolfpsa_objects "${CMAKE_CURRENT_SOURCE_DIR}/src/psa_key_storage.c")
target_link_libraries(wolfpsa_objects PRIVATE wolfSSL)
""",
    "wolfpsa/src/psa_key_storage.c": "#include <wolfssl/wolfcrypt/settings.h>\nint psa_key_storage;\n",
}


class LockAtCompileTime(unittest.TestCase):
    """SINGLE_THREADED needs no Kconfig symbol, so the libraries themselves must refuse it when they compile."""

    SINGLE = "CONFIG_CRUX_ACCESS on wolfPSA needs a multi-threaded wolfCrypt"
    UNLOCKED = "CONFIG_CRUX_ACCESS on wolfPSA needs its lock"

    def build(self, route="", files=None):
        """Configure and build the stand-in; return (step that failed or None, output, checked compile commands)."""
        with tempfile.TemporaryDirectory() as folder:
            source, binary = Path(folder) / "source", Path(folder) / "build"
            for name, text in {**STAND_IN, "route.cmake": route, **(files or {})}.items():
                path = source / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            for step, command in (
                    ("configure", ["cmake", "-S", str(source), "-B", str(binary), f"-DLOCK={LOCK.as_posix()}"]),
                    ("build", ["cmake", "--build", str(binary)])):
                result = subprocess.run(command, capture_output=True, text=True, check=False)
                output = " ".join((result.stdout + result.stderr).split())
                if result.returncode != 0:
                    return step, output, []
            commands = json.loads((binary / "compile_commands.json").read_text())
            return None, output, [entry["command"] for entry in commands
                                  if Path(entry["file"]).name == LOCK_CHECK.name]

    def assert_refused(self, message, route="", files=None, step="build"):
        failed, output, _ = self.build(route, files)
        self.assertEqual(failed, step, output)
        self.assertIn(message, output)

    def test_a_locking_image_builds_with_the_check_in_both_libraries(self):
        failed, output, checked = self.build()
        self.assertIsNone(failed, output)
        self.assertEqual(len(checked), 2, checked)
        for library in ("wolfcrypt_objects", "wolfpsa_objects"):
            self.assertEqual(sum(library in command for command in checked), 1, checked)

    def test_the_portable_switch_of_wolfpsa_counts_as_its_lock(self):
        failed, output, _ = self.build(files={"autoconf.h": "#define WOLFPSA_THREAD_SAFE\n"})
        self.assertIsNone(failed, output)

    def test_a_definition_on_the_wolfssl_interface_is_refused(self):
        self.assert_refused(self.SINGLE, "target_compile_definitions(wolfSSL INTERFACE SINGLE_THREADED)\n")

    def test_an_image_wide_definition_is_refused(self):
        # What zephyr_compile_definitions(SINGLE_THREADED) does.
        self.assert_refused(self.SINGLE, "target_compile_definitions(zephyr_interface INTERFACE SINGLE_THREADED)\n")

    def test_an_image_wide_compiler_option_is_refused(self):
        # What CONFIG_COMPILER_OPT="-DSINGLE_THREADED" does.
        self.assert_refused(self.SINGLE, "target_compile_options(zephyr_interface INTERFACE -DSINGLE_THREADED)\n")

    def test_a_definition_private_to_the_wolfcrypt_library_is_refused(self):
        self.assert_refused(self.SINGLE, "target_compile_definitions(wolfcrypt_objects PRIVATE SINGLE_THREADED)\n")

    def test_a_definition_private_to_the_wolfpsa_library_is_refused(self):
        self.assert_refused(self.SINGLE, "target_compile_definitions(wolfpsa_objects PRIVATE SINGLE_THREADED)\n")

    def test_a_definition_in_a_settings_header_is_refused(self):
        self.assert_refused(self.SINGLE, "target_compile_definitions(wolfSSL INTERFACE "
                                         "STAND_IN_SETTINGS_FILE=\"mine.h\")\n")

    def test_wolfpsa_compiled_without_its_lock_is_refused(self):
        self.assert_refused(self.UNLOCKED, files={"autoconf.h": "\n"})

    def test_a_library_that_cannot_be_found_stops_the_configuration(self):
        # A renamed source or another build of a module must not drop the check silently.
        for library, source in (("wolfssl", "wc_port.c"), ("wolfpsa", "psa_key_storage.c")):
            name = f"{library}/CMakeLists.txt"
            text = STAND_IN[name].replace(source, "renamed.c")
            folder = "wolfcrypt/src" if library == "wolfssl" else "src"
            with self.subTest(library=library):
                self.assert_refused(source, files={name: text, f"{library}/{folder}/renamed.c": "int renamed;\n"},
                                    step="configure")


class ModuleWiring(unittest.TestCase):
    def test_the_lock_check_is_added_for_wolfpsa_only(self):
        block = access_block()
        self.assertRegex(block, r'if\(crux_access_profile STREQUAL "wolf"\)[^()]*(?:\([^()]*\)[^()]*)*?'
                                r'include\("\$\{CMAKE_CURRENT_LIST_DIR\}/access_psa_lock\.cmake"\)\s+'
                                r'crux_access_psa_lock_check\(\)\s+endif\(\)')
        self.assertEqual(MODULE_CMAKE.count("crux_access_psa_lock_check"), 1)

    def test_the_access_block_decides_the_provider_with_the_function(self):
        block = access_block()
        self.assertIn("access_psa_profile.cmake", block)
        self.assertIn("crux_access_psa_profile(", block)
        self.assertNotIn("if(NOT CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)", block)

    def test_the_mbed_lock_refusal_applies_to_the_mbed_profile_only(self):
        block = access_block()
        self.assertRegex(block, r'if\(crux_access_profile STREQUAL "mbed" AND NOT CONFIG_TF_PSA_CRYPTO_USER_CONFIG\)'
                                r'\s+message\(FATAL_ERROR "CONFIG_CRUX_ACCESS needs the locks')

    def test_the_streaming_gcm_of_wolfcrypt_is_added_for_wolfpsa_only(self):
        # The store's multipart AES-GCM is NOT_SUPPORTED on wolfPSA without it, and the wolfSSL module's Kconfig has
        # no option for it (tests/psa_crypto/provider_declarations.cmake).
        block = access_block()
        self.assertRegex(block, r'if\(crux_access_profile STREQUAL "wolf"\)\s+'
                                r'zephyr_compile_definitions\(WOLFSSL_AESGCM_STREAM\)')
        self.assertEqual(MODULE_CMAKE.count("WOLFSSL_AESGCM_STREAM"), 1)

    def test_the_decision_file_reads_kconfig_values_only(self):
        text = PROFILE.read_text()
        for word in ("add_subdirectory", "zephyr_", "target_", "tests/"):
            self.assertNotIn(word, text)


class Documentation(unittest.TestCase):
    def test_the_access_help_states_the_locks_of_either_profile(self):
        kconfig = (REPO / "zephyr/Kconfig").read_text()
        block = re.search(r"(?m)^config CRUX_ACCESS\n((?:[ \t]+.*\n|\n)*)", kconfig).group(1)
        text = " ".join(block.split())
        self.assertNotIn("The image needs the Mbed profile of PSA Crypto", text)
        self.assertIn("CONFIG_CRUX_PSA_THREADING", text)
        self.assertIn("docs/management-in-a-product.md", text)

    def test_the_access_help_names_the_locks_that_a_product_supplies(self):
        kconfig = (REPO / "zephyr/Kconfig").read_text()
        block = re.search(r"(?m)^config CRUX_ACCESS\n((?:[ \t]+.*\n|\n)*)", kconfig).group(1)
        self.assertIn("CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE", block)

    def test_the_access_help_names_what_the_other_profile_refuses(self):
        kconfig = (REPO / "zephyr/Kconfig").read_text()
        block = re.search(r"(?m)^config CRUX_ACCESS\n((?:[ \t]+.*\n|\n)*)", kconfig).group(1)
        text = " ".join(block.split())
        for refused in ("a settings file of the product", "an external build of the library", "a single-threaded build"):
            self.assertIn(refused, text)

    def test_the_guide_states_what_the_wolf_lock_covers_and_how_it_is_checked(self):
        guide = (REPO / "docs/management-in-a-product.md").read_text()
        step = next(line for line in guide.splitlines() if line.startswith("3. **Set the Kconfig symbols.**"))
        self.assertIn("`SINGLE_THREADED`", step)
        self.assertIn("`zephyr/access_psa_lock_check.c`", step)
        self.assertIn("covers wolfPSA's key store", step)

    def test_the_guide_row_names_both_profiles_and_the_wolf_lock(self):
        guide = (REPO / "docs/management-in-a-product.md").read_text()
        row = next(line for line in guide.splitlines() if line.startswith("| `CRUX_ACCESS` |"))
        self.assertIn("CRUX_PSA_THREADING", row)
        self.assertIn("WOLFPSA_THREAD_SAFE", row)
        self.assertIn("WOLFSSL_AESGCM_STREAM", row)


def conf_lines(path):
    return {line.strip() for line in path.read_text().splitlines() if line.strip() and not line.startswith("#")}


class WolfFixture(unittest.TestCase):
    """The native_sim image runs only in a Linux workspace with the wolf projects; its inputs are checked here."""

    FIXTURE = REPO / "tests/native/access_wolfpsa"

    def test_the_image_asks_for_access_through_the_module_on_wolfpsa_with_its_lock(self):
        prj = conf_lines(self.FIXTURE / "prj.conf")
        wolf = conf_lines(self.FIXTURE / "wolf.conf")
        self.assertIn("CONFIG_CRUX_ACCESS=y", prj)
        self.assertIn("CONFIG_PSA_CRYPTO_PROVIDER_CUSTOM=y", wolf)
        self.assertIn("CONFIG_WOLFPSA_THREAD_SAFE=y", wolf)
        for line in prj | wolf:
            self.assertFalse(line.startswith(("CONFIG_WOLFSSL_SETTINGS_FILE", "CONFIG_WOLFSSL_SINGLE_THREADED=y",
                                              "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS", "CONFIG_CRUX_SSH")), line)

    def test_the_image_compiles_no_core_itself(self):
        cmake = (self.FIXTURE / "CMakeLists.txt").read_text()
        for component in ("access", "credential", "security_event"):
            self.assertNotIn(f"components/{component}/src", cmake)

    def test_the_runner_checks_two_runs_and_every_refusal(self):
        runner = (self.FIXTURE / "run_access_wolfpsa.py").read_text()
        for text in ("CONFIG_WOLFPSA_THREAD_SAFE=n", "CONFIG_WOLFSSL_SINGLE_THREADED=y",
                     "CONFIG_WOLFSSL_SETTINGS_FILE=", "CONFIG_WOLFSSL_LIBRARY=y",
                     'CONFIG_COMPILER_OPT="-DSINGLE_THREADED"',
                     "TESTSUITE {suite} succeeded", "first_boot", "later_boot"):
            self.assertIn(text, runner)
        decision = (REPO / "zephyr/access_psa_profile.cmake").read_text()
        decision = " ".join(decision.split())
        self.assertIn("CONFIG_CRUX_ACCESS on wolfPSA needs its lock", decision)
        self.assertIn("CONFIG_CRUX_ACCESS on wolfPSA needs a multi-threaded wolfCrypt", decision)


class WolfRunnerOutputFolder(unittest.TestCase):
    """The runner builds with west in the workspace folder, so a relative --output must mean the caller's folder."""

    def test_a_relative_output_is_the_folder_of_the_caller(self):
        sys.path.insert(0, str(WolfFixture.FIXTURE))
        try:
            import run_access_wolfpsa
        finally:
            sys.path.remove(str(WolfFixture.FIXTURE))

        def fake_run(command, cwd=None, **_):
            # Plays west: the build folder is relative to the folder west runs in.
            if command[0] == "west":
                build_dir = Path(cwd or os.getcwd()) / command[command.index("-d") + 1]
                (build_dir / "zephyr").mkdir(parents=True, exist_ok=True)
                (build_dir / "zephyr/.config").write_text("\n".join(run_access_wolfpsa.EXPECTED_CONFIG) + "\n")
                return subprocess.CompletedProcess(command, 0, stdout="")
            return subprocess.CompletedProcess(command, 1, stdout="")

        with tempfile.TemporaryDirectory() as caller, tempfile.TemporaryDirectory() as workspace:
            previous = os.getcwd()
            os.chdir(caller)
            try:
                argv = ["run_access_wolfpsa.py", "--workspace", workspace, "--output", "build/out"]
                with mock.patch.object(sys, "argv", argv), mock.patch.object(sys, "platform", "linux"), \
                        mock.patch.object(run_access_wolfpsa.subprocess, "run", side_effect=fake_run), \
                        contextlib.redirect_stdout(io.StringIO()):
                    code = run_access_wolfpsa.main()
            finally:
                os.chdir(previous)
            self.assertTrue((Path(caller) / "build/out/image/zephyr/.config").is_file())
            self.assertFalse((Path(workspace) / "build").exists())
            self.assertTrue((Path(caller) / "build/out/build.log").is_file())
            self.assertEqual(code, 1)  # the fake image does not run, and the fake refusal builds pass


if __name__ == "__main__":
    unittest.main()
