# SPDX-License-Identifier: Apache-2.0
"""SSH takes the Wolf profile, or Mbed TLS as the only TLS stack with wolfCrypt for SSH (ADR-0034).

components/ssh/ports/zephyr/crypto_profile.cmake decides from Kconfig values, so these cases run it in CMake's
script mode without a Zephyr workspace. Each condition of the combined profile has a case that leaves only that one
out, and the message must name it. tests/build/test_ssh_zephyr_boundary.py checks that the module calls the decision.
"""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CMAKE = shutil.which("cmake")
PROFILE = ROOT / "components/ssh/ports/zephyr/crypto_profile.cmake"
ANCHOR = "docs/plans/secure-management-design.md#provider-profiles"

WOLF = {
    "CONFIG_PSA_CRYPTO_PROVIDER_CUSTOM": "y",
    "CONFIG_WOLFPSA": "y",
    "CONFIG_WOLFSSL": "y",
    "CONFIG_WOLFSSL_BUILTIN": "y",
}
# Mbed TLS for PSA and TLS, wolfCrypt for SSH, and Zephyr's default random source on a board whose entropy driver
# gives a seed: the entropy driver route.
COMBINED = {
    "CONFIG_MBEDTLS": "y",
    "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS": "y",
    "CONFIG_WOLFSSL": "y",
    "CONFIG_WOLFSSL_BUILTIN": "y",
    "CONFIG_WOLFSSL_CRYPTO_ONLY": "y",
    "CONFIG_WOLFSSL_AES_CONSTANT_TIME": "y",
    "CONFIG_TF_PSA_CRYPTO_USER_CONFIG": "y",
    "CONFIG_ENTROPY_NEEDS_PRNG": "y",
    "CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY": "y",
}


def without(settings, *names):
    return {key: value for key, value in settings.items() if key not in names}


# The other accepted random source: a cryptographically secure generator of Zephyr.
EXTERNAL = dict(without(COMBINED, "CONFIG_ENTROPY_NEEDS_PRNG", "CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY"),
                CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG="y")
TEST_IMAGE = {"CRUX_SSH_TEST_IMAGE": "ON", "CONFIG_BOARD_NATIVE_SIM": "y"}


def decide(settings):
    """Run crux_ssh_crypto_profile() with these values; return (exit code, profile, one-line stderr)."""
    with tempfile.TemporaryDirectory() as folder:
        script = Path(folder) / "decide.cmake"
        lines = [f'set({name} "{value}")' for name, value in settings.items()]
        lines += [f'include("{PROFILE.as_posix()}")', "crux_ssh_crypto_profile(profile)",
                  'message(STATUS "profile=${profile}")']
        script.write_text("\n".join(lines) + "\n")
        result = subprocess.run([CMAKE, "-P", str(script)], capture_output=True, text=True, check=False)
    found = re.search(r"profile=(\w*)", result.stdout)
    return result.returncode, found.group(1) if found else None, " ".join(result.stderr.split())


@unittest.skipUnless(CMAKE, "CMake is required")
class CryptoProfile(unittest.TestCase):
    def assert_accepted(self, settings, profile):
        self.assertEqual(decide(settings), (0, profile, ""))

    def assert_refused(self, settings, *names):
        """The image is refused, and the message names these settings and no other of the listed conditions."""
        code, profile, text = decide(settings)
        self.assertNotEqual(code, 0, f"accepted as {profile}")
        self.assertIn(ANCHOR, text)
        missing = re.search(r"This image has these faults: (.*?) See docs/", text)
        self.assertIsNotNone(missing, text)
        faults = re.findall(r"\((\d+)\)", missing.group(1))
        self.assertEqual(len(faults), len(names), text)
        for name in names:
            self.assertIn(name, missing.group(1))


class AcceptedProfiles(CryptoProfile):
    def test_an_image_without_mbed_tls_is_the_wolf_profile(self):
        self.assert_accepted(WOLF, "wolf")
        # The provider suites have no PSA provider at all, and draw on a test generator.
        self.assert_accepted({"CONFIG_WOLFSSL": "y", "CONFIG_TEST_RANDOM_GENERATOR": "y"}, "wolf")

    def test_the_wolf_profile_gets_no_new_rule(self):
        for name in ("CONFIG_CRUX_SYSLOG", "CONFIG_WOLFSSL_SINGLE_THREADED", "CONFIG_ENTROPY_NEEDS_PRNG"):
            with self.subTest(name=name):
                self.assert_accepted(dict(WOLF, **{name: "y"}), "wolf")

    def test_mbed_tls_with_wolfcrypt_for_ssh_is_accepted_on_the_entropy_driver(self):
        self.assert_accepted(COMBINED, "mbed")

    def test_mbed_tls_with_wolfcrypt_for_ssh_is_accepted_on_a_secure_external_generator(self):
        self.assert_accepted(EXTERNAL, "mbed")

    def test_access_makes_no_difference(self):
        self.assert_accepted(dict(COMBINED, CONFIG_CRUX_ACCESS="y"), "mbed")


class RefusedImages(CryptoProfile):
    def test_a_plain_mbed_tls_image_is_refused(self):
        plain = {"CONFIG_MBEDTLS": "y", "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS": "y", "CONFIG_WOLFSSL": "y",
                 "CONFIG_WOLFSSL_BUILTIN": "y", "CONFIG_MBEDTLS_PSA_DRIVER_GET_ENTROPY": "y"}
        self.assert_refused(plain, "CONFIG_WOLFSSL_CRYPTO_ONLY=y", "CONFIG_WOLFSSL_AES_CONSTANT_TIME=y",
                            "CONFIG_CRUX_PSA_THREADING=y")

    def test_mbed_tls_beside_the_wolf_profile_is_refused(self):
        # Mbed TLS as a library, with wolfPSA as the PSA provider: two TLS stacks and the wrong provider.
        code, _, text = decide(dict(WOLF, CONFIG_MBEDTLS="y"))
        self.assertNotEqual(code, 0)
        for name in ("CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS=y", "CONFIG_WOLFPSA", "CONFIG_WOLFSSL_CRYPTO_ONLY=y"):
            self.assertIn(name, text)

    def test_each_missing_setting_is_named(self):
        for setting, name in {
            "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS": "CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS=y",
            "CONFIG_WOLFSSL_CRYPTO_ONLY": "CONFIG_WOLFSSL_CRYPTO_ONLY=y",
            "CONFIG_WOLFSSL_AES_CONSTANT_TIME": "CONFIG_WOLFSSL_AES_CONSTANT_TIME=y",
            "CONFIG_WOLFSSL_BUILTIN": "CONFIG_WOLFSSL_BUILTIN=y",
        }.items():
            with self.subTest(setting=setting):
                self.assert_refused(without(COMBINED, setting), name)

    def test_the_provider_alone_selects_the_rules(self):
        # CONFIG_MBEDTLS is selected by the provider, and the check does not rest on it.
        self.assert_accepted(without(COMBINED, "CONFIG_MBEDTLS"), "mbed")
        self.assert_refused(without(COMBINED, "CONFIG_MBEDTLS", "CONFIG_WOLFSSL_CRYPTO_ONLY"),
                            "CONFIG_WOLFSSL_CRYPTO_ONLY=y")

    def test_each_setting_that_must_be_off_is_named(self):
        for setting in ("CONFIG_WOLFPSA", "CONFIG_WOLFSSL_SINGLE_THREADED", "CONFIG_WOLFSSL_HAS_SETTINGS_FILE"):
            with self.subTest(setting=setting):
                name = setting.replace("HAS_SETTINGS_FILE", "SETTINGS_FILE")
                self.assert_refused(dict(COMBINED, **{setting: "y"}), name)

    def test_a_settings_file_name_alone_is_refused(self):
        self.assert_refused(dict(COMBINED, CONFIG_WOLFSSL_SETTINGS_FILE="mine.h"), "CONFIG_WOLFSSL_SETTINGS_FILE")
        self.assert_accepted(dict(COMBINED, CONFIG_WOLFSSL_SETTINGS_FILE=""), "mbed")

    def test_a_psa_core_without_locks_is_refused_with_or_without_access(self):
        unlocked = without(COMBINED, "CONFIG_TF_PSA_CRYPTO_USER_CONFIG")
        for access in ({}, {"CONFIG_CRUX_ACCESS": "y"}):
            with self.subTest(access=access):
                self.assert_refused(dict(unlocked, **access), "CONFIG_CRUX_PSA_THREADING=y")

    def test_remote_syslog_is_refused_naming_the_option_that_removes_its_transport(self):
        self.assert_refused(dict(COMBINED, CONFIG_CRUX_SYSLOG="y"), "CONFIG_CRUX_SYSLOG")
        self.assertIn("removes the TLS layer of its only transport",
                      decide(dict(COMBINED, CONFIG_CRUX_SYSLOG="y"))[2])
        self.assertIn("CONFIG_WOLFSSL_CRYPTO_ONLY", decide(dict(COMBINED, CONFIG_CRUX_SYSLOG="y"))[2])


class RandomSource(CryptoProfile):
    """No accepted image falls back to a generator that is not cryptographically secure."""

    def test_no_random_source_is_refused(self):
        self.assert_refused(without(EXTERNAL, "CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG"),
                            "CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG=y")

    def test_the_external_generator_over_a_seed_only_device_is_refused(self):
        self.assert_refused(dict(EXTERNAL, CONFIG_ENTROPY_NEEDS_PRNG="y"), "CONFIG_ENTROPY_NEEDS_PRNG")

    def test_a_generator_that_is_not_secure_is_refused(self):
        self.assert_refused(dict(EXTERNAL, CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG="y"),
                            "CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG")

    def test_a_test_generator_is_refused_on_both_routes(self):
        for route in (COMBINED, EXTERNAL):
            for name in ("CONFIG_TEST_RANDOM_GENERATOR", "CONFIG_TEST_CSPRNG_GENERATOR"):
                with self.subTest(name=name, external=route is EXTERNAL):
                    self.assert_refused(dict(route, **{name: "y"}), name)

    def test_keeping_the_falling_back_entropy_source_is_refused(self):
        self.assert_refused(dict(COMBINED, CRUX_MBEDTLS_ENTROPY_CONTROL="ON"), "CRUX_MBEDTLS_ENTROPY_CONTROL")

    def test_native_sim_alone_declares_nothing(self):
        self.assert_refused(dict(EXTERNAL, CONFIG_BOARD_NATIVE_SIM="y", CONFIG_ENTROPY_NEEDS_PRNG="y"),
                            "CONFIG_ENTROPY_NEEDS_PRNG")

    def test_a_declared_test_image_may_use_test_random_sources(self):
        for name in ("CONFIG_ENTROPY_NEEDS_PRNG", "CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG_ALLOW_NON_CSPRNG",
                     "CONFIG_TEST_RANDOM_GENERATOR", "CONFIG_TEST_CSPRNG_GENERATOR"):
            with self.subTest(name=name):
                self.assert_accepted(dict(EXTERNAL, **TEST_IMAGE, **{name: "y"}), "mbed")
        self.assert_accepted(dict(COMBINED, **TEST_IMAGE, CRUX_MBEDTLS_ENTROPY_CONTROL="ON"), "mbed")

    def test_a_declared_test_image_keeps_every_other_rule(self):
        self.assert_refused(dict(without(COMBINED, "CONFIG_WOLFSSL_CRYPTO_ONLY"), **TEST_IMAGE),
                            "CONFIG_WOLFSSL_CRYPTO_ONLY=y")
        self.assert_refused(dict(without(EXTERNAL, "CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG"), **TEST_IMAGE),
                            "CONFIG_MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG=y")

    def test_the_declaration_is_refused_outside_native_sim(self):
        self.assert_refused(dict(COMBINED, CRUX_SSH_TEST_IMAGE="ON"), "CRUX_SSH_TEST_IMAGE")
        self.assert_refused(dict(COMBINED, CRUX_SSH_TEST_IMAGE="ON", CONFIG_TEST_RANDOM_GENERATOR="y"),
                            "CRUX_SSH_TEST_IMAGE", "CONFIG_TEST_RANDOM_GENERATOR")


if __name__ == "__main__":
    unittest.main()
