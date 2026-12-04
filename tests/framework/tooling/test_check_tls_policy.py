# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/check_tls_policy.py, the TLS policy check of criterion 39 (requirement SEC7).

The rules held here, on the resolved .config of a build:

- the Kconfig must describe the whole Mbed TLS configuration: Zephyr's own Mbed TLS with its default
  configuration files, no Mbed TLS user file, no TF-PSA-Crypto driver file, and a TF-PSA-Crypto user
  file only when it defines nothing but the reviewed thread locks; no other TLS library;
- protocols: TLS 1.2, TLS 1.3 and DTLS (1.2) only; any other protocol symbol fails;
- TLS 1.2 key exchanges: ECDHE only (ECDSA, RSA, PSK); PSK, EC J-PAKE, the "all" switch and any
  unknown key exchange fail;
- TLS 1.2 cipher modes: CBC, the only mode of Mbed TLS's TLS 1.2 suites without authenticated
  encryption that Kconfig can enable, fails;
- cipher suite symbols: only ECDHE suites with authenticated encryption and TLS 1.3 suites; a known
  refused suite and an unknown suite symbol fail (fail closed);
- TLS 1.3 key exchange modes: ephemeral and PSK with ephemeral pass; PSK alone, which has no
  ephemeral key exchange, and an unknown mode fail;
- the reference configuration states the key type of the device identity, the type is known, and the
  build enables what that type needs;
- this repository's base configuration holds the statement, and the CI map runs the check on the
  board build of the base image after base-config.
"""

import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "scripts" / "framework" / "check_tls_policy.py"
sys.path.insert(0, str(ROOT / "scripts" / "framework"))
sys.path.insert(0, str(ROOT / "tests" / "framework" / "tooling"))

import check_tls_policy  # noqa: E402
import ci_map  # noqa: E402

# The TLS part of a resolved .config like the base image's (Zephyr v4.5.0 symbol names).
GOOD_CONFIG = """\
CONFIG_MBEDTLS=y
CONFIG_MBEDTLS_BUILTIN=y
CONFIG_MBEDTLS_CONFIG_FILE="config-mbedtls.h"
CONFIG_MBEDTLS_USER_CONFIG_FILE=""
CONFIG_MBEDTLS_SSL_PROTO_TLS1_2=y
# CONFIG_MBEDTLS_SSL_PROTO_DTLS is not set
CONFIG_MBEDTLS_SSL_PROTO_TLS1_3=y
# CONFIG_MBEDTLS_KEY_EXCHANGE_ALL_ENABLED is not set
# CONFIG_MBEDTLS_KEY_EXCHANGE_PSK_ENABLED is not set
CONFIG_MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED=y
CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED=y
# CONFIG_PSA_WANT_ALG_CBC_NO_PADDING is not set
CONFIG_PSA_WANT_ALG_GCM=y
CONFIG_PSA_WANT_ECC_SECP_R1_256=y
CONFIG_PSA_WANT_ALG_ECDSA=y
CONFIG_PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_GENERATE=y
CONFIG_TF_PSA_CRYPTO_CONFIG_FILE="config-tf-psa-crypto.h"
CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE="crux_tf_psa_user_config.h"
CONFIG_TF_PSA_CRYPTO_USER_CONFIG=y
CONFIG_MBEDTLS_CIPHERSUITE_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256=y
# CONFIG_MBEDTLS_CIPHERSUITE_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256 is not set
CONFIG_MBEDTLS_CIPHERSUITE_TLS1_3_AES_128_GCM_SHA256=y
"""
REFERENCE = "# Device identity key type: ECDSA P-256\nCONFIG_MBEDTLS=y\n"
USER_CONFIG = "/* locks */\n#define MBEDTLS_THREADING_C\n#define MBEDTLS_THREADING_ALT\n"


def with_lines(config, add=(), drop=()):
    lines = [line for line in config.splitlines() if not any(line.startswith(d) for d in drop)]
    return "\n".join(lines + list(add)) + "\n"


class Run:
    """Run the check on a throwaway .config, reference configuration and header root."""

    def __init__(self, config=GOOD_CONFIG, reference=REFERENCE, headers=None):
        self._dir = tempfile.TemporaryDirectory()
        root = pathlib.Path(self._dir.name)
        self.config = root / "build/zephyr/.config"
        self.config.parent.mkdir(parents=True)
        self.config.write_text(config)
        self.reference = root / "base.conf"
        self.reference.write_text(reference)
        self.headers = root / "crux"
        if headers is None:
            headers = {"zephyr/psa_threading/crux_tf_psa_user_config.h": USER_CONFIG}
        for name, text in headers.items():
            path = self.headers / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        self.headers.mkdir(exist_ok=True)

    def problems(self):
        try:
            return check_tls_policy.problems(self.config, self.reference, self.headers)
        finally:
            self._dir.cleanup()


def problems(**kwargs):
    return Run(**kwargs).problems()


class Policy(unittest.TestCase):
    def assert_fails(self, config, words, **kwargs):
        found = problems(config=config, **kwargs)
        self.assertTrue(found, "expected a problem")
        self.assertTrue(any(words in p for p in found), found)

    def test_the_base_like_configuration_passes(self):
        self.assertEqual([], problems())

    def test_disabled_symbols_do_not_count(self):
        config = with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_KEY_EXCHANGE_PSK_ENABLED=n",
                                              "# CONFIG_MBEDTLS_SSL_PROTO_TLS1_1 is not set"])
        self.assertEqual([], problems(config=config))

    def test_protocols(self):
        self.assertEqual([], problems(config=with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_SSL_PROTO_DTLS=y"])))
        for symbol in ("CONFIG_MBEDTLS_SSL_PROTO_TLS1_1", "CONFIG_MBEDTLS_SSL_PROTO_TLS1",
                       "CONFIG_MBEDTLS_SSL_PROTO_SSL3", "CONFIG_MBEDTLS_SSL_PROTO_NEW"):
            with self.subTest(symbol=symbol):
                self.assert_fails(with_lines(GOOD_CONFIG, add=[f"{symbol}=y"]), symbol)

    def test_tls_1_2_key_exchanges(self):
        for symbol in ("ECDHE_RSA_ENABLED", "ECDHE_PSK_ENABLED"):
            with self.subTest(symbol=symbol):
                config = with_lines(GOOD_CONFIG, add=[f"CONFIG_MBEDTLS_KEY_EXCHANGE_{symbol}=y"])
                self.assertEqual([], problems(config=config))
        for symbol in ("PSK_ENABLED", "ECJPAKE_ENABLED", "ALL_ENABLED", "ECDH_ECDSA_ENABLED",
                       "ECDH_RSA_ENABLED", "RSA_ENABLED", "SOMETHING_NEW"):
            with self.subTest(symbol=symbol):
                self.assert_fails(with_lines(GOOD_CONFIG, add=[f"CONFIG_MBEDTLS_KEY_EXCHANGE_{symbol}=y"]),
                                  f"CONFIG_MBEDTLS_KEY_EXCHANGE_{symbol}")

    def test_tls_1_3_key_exchange_modes(self):
        # Ephemeral and PSK with ephemeral both run an ephemeral key exchange and pass.
        config = with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL_ENABLED=y"])
        self.assertEqual([], problems(config=config))
        # PSK alone has no ephemeral key exchange, so no forward secrecy: refused (maintainer decision of
        # 2026-11-28).
        self.assert_fails(
            with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED=y"]),
            "CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED")
        self.assert_fails(
            with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_NEW_ENABLED=y"]),
            "CONFIG_MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_NEW_ENABLED")

    def test_cbc_enables_tls_1_2_suites_without_authenticated_encryption(self):
        self.assert_fails(with_lines(GOOD_CONFIG, add=["CONFIG_PSA_WANT_ALG_CBC_NO_PADDING=y"]),
                          "CONFIG_PSA_WANT_ALG_CBC_NO_PADDING")
        # Without TLS 1.2 no TLS 1.2 suite is built, so CBC for other uses is not a TLS suite.
        config = with_lines(GOOD_CONFIG, add=["CONFIG_PSA_WANT_ALG_CBC_NO_PADDING=y"],
                            drop=["CONFIG_MBEDTLS_SSL_PROTO_TLS1_2=", "CONFIG_MBEDTLS_KEY_EXCHANGE_ECDHE",
                                  "CONFIG_MBEDTLS_CIPHERSUITE_TLS_ECDHE"])
        self.assertEqual([], problems(config=config))

    def test_every_allowed_suite_passes(self):
        for suite in check_tls_policy.ALLOWED_SUITES:
            with self.subTest(suite=suite):
                config = with_lines(GOOD_CONFIG, add=[f"CONFIG_MBEDTLS_CIPHERSUITE_{suite}=y"])
                self.assertEqual([], problems(config=config))

    def test_refused_and_unknown_suites_fail(self):
        for suite in ("TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256", "TLS_ECDHE_PSK_WITH_AES_256_CBC_SHA384",
                      "TLS_PSK_WITH_AES_256_CBC_SHA384", "TLS_PSK_WITH_AES_128_GCM_SHA256",
                      "ECJPAKE_WITH_AES_128_CCM_8"):
            with self.subTest(suite=suite):
                self.assert_fails(with_lines(GOOD_CONFIG, add=[f"CONFIG_MBEDTLS_CIPHERSUITE_{suite}=y"]),
                                  f"CONFIG_MBEDTLS_CIPHERSUITE_{suite}")
        self.assert_fails(
            with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_CIPHERSUITE_TLS_ECDHE_ECDSA_WITH_ARIA_128_GCM_SHA256=y"]),
            "unknown")

    def test_the_allowed_suites_are_ecdhe_with_authenticated_encryption_or_tls_1_3(self):
        for suite in check_tls_policy.ALLOWED_SUITES:
            with self.subTest(suite=suite):
                self.assertRegex(suite, r"^(TLS1_3_|TLS_ECDHE_(ECDSA|RSA)_WITH_.*(GCM|CCM|POLY1305))")
                self.assertNotIn("CBC", suite)


class ConfigurationFiles(unittest.TestCase):
    def assert_fails(self, config, words, **kwargs):
        found = problems(config=config, **kwargs)
        self.assertTrue(any(words in p for p in found), found)

    def test_mbed_tls_must_be_zephyrs_own_and_enabled(self):
        self.assert_fails(with_lines(GOOD_CONFIG, drop=["CONFIG_MBEDTLS=y"]), "CONFIG_MBEDTLS=y")
        self.assert_fails(with_lines(GOOD_CONFIG, drop=["CONFIG_MBEDTLS_BUILTIN"]), "CONFIG_MBEDTLS_BUILTIN")

    def test_other_configuration_files_fail(self):
        cases = {
            'CONFIG_MBEDTLS_CONFIG_FILE="mine.h"': "CONFIG_MBEDTLS_CONFIG_FILE",
            'CONFIG_MBEDTLS_USER_CONFIG_FILE="mine.h"': "CONFIG_MBEDTLS_USER_CONFIG_FILE",
            'CONFIG_MBEDTLS_CFG_FILE="mine.h"': "CONFIG_MBEDTLS_CFG_FILE",
            "CONFIG_MBEDTLS_USER_CONFIG_ENABLE=y": "CONFIG_MBEDTLS_USER_CONFIG_ENABLE",
            'CONFIG_TF_PSA_CRYPTO_CONFIG_FILE="mine.h"': "CONFIG_TF_PSA_CRYPTO_CONFIG_FILE",
            'CONFIG_TF_PSA_CRYPTO_DRIVER_CONFIG_FILE="drv.h"': "CONFIG_TF_PSA_CRYPTO_DRIVER_CONFIG_FILE",
            "CONFIG_WOLFSSL=y": "CONFIG_WOLFSSL",
        }
        for line, words in cases.items():
            symbol = line.split("=")[0]
            with self.subTest(line=line):
                self.assert_fails(with_lines(GOOD_CONFIG, add=[line], drop=[symbol + "="]), words)

    def test_an_empty_or_absent_user_file_passes(self):
        config = with_lines(GOOD_CONFIG, add=['CONFIG_TF_PSA_CRYPTO_USER_CONFIG_FILE=""'],
                            drop=["CONFIG_TF_PSA_CRYPTO_USER_CONFIG"])
        self.assertEqual([], problems(config=config, headers={}))
        config = with_lines(GOOD_CONFIG, drop=["CONFIG_TF_PSA_CRYPTO_USER_CONFIG", "CONFIG_MBEDTLS_USER_CONFIG"])
        self.assertEqual([], problems(config=config, headers={}))

    def test_the_tf_psa_user_file_may_define_only_the_thread_locks(self):
        name = "zephyr/psa_threading/crux_tf_psa_user_config.h"
        for text in (USER_CONFIG + "#define PSA_WANT_ALG_CBC_NO_PADDING 1\n",
                     USER_CONFIG + "#define MBEDTLS_SSL_NULL_CIPHERSUITES\n",
                     USER_CONFIG + "#undef MBEDTLS_SSL_PROTO_TLS1_3\n",
                     USER_CONFIG + '#include "more.h"\n'):
            with self.subTest(text=text.splitlines()[-1]):
                found = problems(headers={name: text})
                self.assertTrue(any("crux_tf_psa_user_config.h" in p for p in found), found)

    def test_a_missing_or_ambiguous_user_file_fails(self):
        found = problems(headers={})
        self.assertTrue(any("not found" in p for p in found), found)
        found = problems(headers={"a/crux_tf_psa_user_config.h": USER_CONFIG,
                                  "b/crux_tf_psa_user_config.h": USER_CONFIG})
        self.assertTrue(any("more than one" in p for p in found), found)


class KeyType(unittest.TestCase):
    def test_the_statement_is_required(self):
        found = problems(reference="CONFIG_MBEDTLS=y\n")
        self.assertTrue(any("key type" in p for p in found), found)

    def test_an_unknown_key_type_fails(self):
        found = problems(reference="# Device identity key type: RSA 1024\n")
        self.assertTrue(any("RSA 1024" in p for p in found), found)

    def test_the_build_enables_what_the_key_type_needs(self):
        for symbol in ("CONFIG_PSA_WANT_ECC_SECP_R1_256", "CONFIG_PSA_WANT_ALG_ECDSA",
                       "CONFIG_PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_GENERATE"):
            with self.subTest(symbol=symbol):
                found = problems(config=with_lines(GOOD_CONFIG, drop=[symbol + "="]))
                self.assertTrue(any(symbol in p for p in found), found)


class Command(unittest.TestCase):
    def run_script(self, config):
        run = Run(config=config)
        try:
            return subprocess.run(
                [sys.executable, str(SCRIPT), "--config", str(run.config), "--reference", str(run.reference),
                 "--header-root", str(run.headers)], capture_output=True, text=True)
        finally:
            run._dir.cleanup()

    def test_exit_status(self):
        good = self.run_script(GOOD_CONFIG)
        self.assertEqual(0, good.returncode, good.stdout + good.stderr)
        bad = self.run_script(with_lines(GOOD_CONFIG, add=["CONFIG_MBEDTLS_KEY_EXCHANGE_PSK_ENABLED=y"]))
        self.assertEqual(1, bad.returncode, bad.stdout + bad.stderr)
        self.assertIn("CONFIG_MBEDTLS_KEY_EXCHANGE_PSK_ENABLED", bad.stderr)

    def test_a_missing_config_is_a_usage_error(self):
        result = subprocess.run([sys.executable, str(SCRIPT), "--config", "/nonexistent/.config",
                                 "--reference", str(ROOT / "tests/framework/fixture/image/conf/base.conf"), "--header-root", str(ROOT)],
                                capture_output=True, text=True)
        self.assertEqual(2, result.returncode, result.stdout + result.stderr)


class ThisRepository(unittest.TestCase):
    def test_the_base_configuration_states_the_key_type(self):
        text = (ROOT / "tests/framework/fixture/image/conf/base.conf").read_text()
        self.assertEqual("ECDSA P-256", check_tls_policy.stated_key_type(text))
        for line in ("CONFIG_PSA_WANT_ECC_SECP_R1_256=y", "CONFIG_PSA_WANT_ALG_ECDSA=y",
                     "CONFIG_PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_GENERATE=y"):
            self.assertIn(line, text.splitlines())

    def test_the_base_configuration_requests_only_allowed_symbols(self):
        # The requested values only; the resolved .config is checked in CI.
        config = (ROOT / "tests/framework/fixture/image/conf/base.conf").read_text()
        values = check_tls_policy.parse_config(config)
        for symbol in values:
            if symbol.startswith("CONFIG_MBEDTLS_CIPHERSUITE_"):
                self.assertIn(symbol.removeprefix("CONFIG_MBEDTLS_CIPHERSUITE_"), check_tls_policy.ALLOWED_SUITES)
            if symbol.startswith("CONFIG_MBEDTLS_SSL_PROTO_"):
                self.assertIn(symbol, check_tls_policy.ALLOWED_PROTOCOLS)


@ci_map.needs_tomllib
class CiMap(unittest.TestCase):
    def test_the_base_job_runs_the_check_on_the_board_build_after_base_config(self):
        ids = ci_map.ids("framework-base")
        self.assertIn("base-tls-policy", ids)
        self.assertEqual(ids.index("base-config") + 1, ids.index("base-tls-policy"))
        run = ci_map.run("base-tls-policy")
        self.assertTrue(run.startswith("cd ..\n"), run)
        self.assertIn("python crux/scripts/framework/check_tls_policy.py", run)
        self.assertIn("--config crux/build/base/zephyr/.config", run)
        self.assertIn("--reference crux/tests/framework/fixture/image/conf/base.conf", run)
        self.assertIn("--header-root crux", run)
        # The scope code: every change except a documentation-only one while it is developed.
        self.assertNotIn("scope", ci_map.check("base-tls-policy"))


if __name__ == "__main__":
    unittest.main()
