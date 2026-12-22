# SPDX-License-Identifier: Apache-2.0
"""CONFIG_CRUX_ACCESS takes the PSA Crypto provider of either profile, with its locks.

Access, the credential store and their PSA ports are provider-neutral (docs/psa-crypto-qualification.md). The
module accepts the Mbed profile, with the core locks of CONFIG_CRUX_PSA_THREADING (test_psa_threading_provider.py),
and wolfPSA, whose own lock serialises its key store. wolfPSA's lock works only on a multi-threaded wolfCrypt, which
the configuration can show only on the wolfSSL module's own Kconfig settings, so an image that cannot show it is
refused. The provider decision is a function of zephyr/access_psa_profile.cmake, which these cases run in CMake's
script mode, so the Host job needs no Zephyr workspace. tests/native/access_wolfpsa builds and runs a wolfPSA image.
"""
import contextlib
import io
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

    def test_wolfpsa_on_an_external_wolfssl_library_is_refused(self):
        self.assert_refused(dict(without(WOLF, "CONFIG_WOLFSSL_BUILTIN"), CONFIG_WOLFSSL_LIBRARY="y"),
                            "CONFIG_WOLFSSL_BUILTIN")


class ModuleWiring(unittest.TestCase):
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

    def test_the_runner_checks_two_runs_and_both_refusals(self):
        runner = (self.FIXTURE / "run_access_wolfpsa.py").read_text()
        for text in ("CONFIG_WOLFPSA_THREAD_SAFE=n", "CONFIG_WOLFSSL_SINGLE_THREADED=y",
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
