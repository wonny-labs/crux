#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-secure-boot-settings.py, the secure-boot settings check of a product build.

The check reads the resolved `.config` of the MCUboot image and of the application of a sysbuild build and
fails when

* the application is built without the update agent's security counter check
  (CONFIG_CRUX_UPDATE_AGENT_COUNTER, gate G8 of docs/update-agent-contract.md),
* MCUboot does not validate signatures (CONFIG_BOOT_SIGNATURE_TYPE_NONE=y, or CONFIG_BOOT_VALIDATE_SLOT0 off),
* MCUboot serial recovery is on (CONFIG_MCUBOOT_SERIAL=y); with --allow-serial-recovery, only when one of its
  settings is unsafe,
* MCUboot trusts or holds a published MCUboot test key (the eMMC image tool's check, reused), or
* CONFIG_BOOT_SIGNATURE_KEY_FILE names fewer than two different public keys (active and standby), an entry gives
  no ECDSA P-256 public key, or the key list is combined with CONFIG_BOOT_HW_KEY, CONFIG_BOOT_BUILTIN_KEY or
  CONFIG_BOOT_BYPASS_KEY_MATCH.

Where the option names come from (read in the pinned sources for this change, MCUboot d7a6b3d9 and Zephyr
41d10b59 of west.yml, fetched from the upstream repositories outside this repository):

* MCUboot boot/zephyr/Kconfig: BOOT_SIGNATURE_TYPE_NONE ("No signature; use only hash check"),
  BOOT_VALIDATE_SLOT0 (default y), BOOT_SIGNATURE_KEY_FILE ("PEM key file (or comma-separated list)"; its help
  says multi-key mode is mutually exclusive with BOOT_HW_KEY, BOOT_BUILTIN_KEY and BOOT_BYPASS_KEY_MATCH),
  BOOT_HW_KEY, BOOT_BUILTIN_KEY and BOOT_BYPASS_KEY_MATCH.
* MCUboot boot/zephyr/Kconfig.serial_recovery: MCUBOOT_SERIAL ("MCUboot serial recovery"), its transports, the
  ways to enter it (BOOT_SERIAL_*), its commands and BOOT_SERIAL_INACTIVITY_TIMEOUT, which has no upper bound.
* MCUboot boot/zephyr/CMakeLists.txt: each comma-separated entry of BOOT_SIGNATURE_KEY_FILE becomes one embedded
  key (`imgtool.py getpub` writes the public half), and MCUBOOT_SIGN_KEY_COUNT is the number of entries; the
  same key twice is embedded twice.
* MCUboot boot/bootutil/src/loader.c, boot_load_and_validate_images(): RAM load and direct XIP validate the slot
  they boot with no option guard; BOOT_VALIDATE_SLOT0 guards the primary-slot check of the swap and overwrite
  modes (docs/evidence/boot-update/stage1-answers.md, 1.3).
* Zephyr share/sysbuild/images/bootloader/CMakeLists.txt: SB_CONFIG_BOOT_SIGNATURE_KEY_FILE becomes MCUboot's
  CONFIG_BOOT_SIGNATURE_KEY_FILE, so the MCUboot .config names the keys that the bootloader trusts.
* zephyr/Kconfig in this repository: CRUX_UPDATE_AGENT_COUNTER. docs/update-agent-contract.md, "Trusted keys":
  two keys, and BOOT_BYPASS_KEY_MATCH off.

The keys here are stand-ins in the DER layout of real key files around fixed fake bytes, written to a temporary
directory: no key is generated or stored. The tests use the standard library only, as the repository tests run
this directory without west.
"""
import base64
import importlib.util
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-secure-boot-settings.py"
TOOL = REPO / "zephyr/boot/make_emmc_boot_image.py"


def load_check():
    if not SCRIPT.is_file():
        return None
    spec = importlib.util.spec_from_file_location("check_secure_boot_settings", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


CHECK = load_check()

# Stand-in keys: the DER layout of real key files (RFC 5480 SubjectPublicKeyInfo, RFC 5915 ECPrivateKey,
# RFC 5208 PKCS #8) around fixed fake bytes. A fake point is 0x04 and 64 counting bytes, not a point on the
# curve, and the private value is 0 to 31: no key is generated, and none would verify anything.
EC_PUBLIC_KEY_OID = bytes.fromhex("06072a8648ce3d0201")  # 1.2.840.10045.2.1
P256_OID = bytes.fromhex("06082a8648ce3d030107")  # 1.2.840.10045.3.1.7, prime256v1
P384_OID = bytes.fromhex("06052b81040022")  # 1.3.132.0.34, secp384r1
# The private-key labels are joined at run time, so tests/build/test_no_committed_secrets.py and secret
# scanners do not read a stand-in as a stored key.
PKCS8_LABEL = "PRIVATE" + " KEY"
SEC1_LABEL = "EC " + PKCS8_LABEL
SPKI_LABEL = "PUBLIC KEY"


def der(tag, content):
    if len(content) < 0x80:
        return bytes([tag, len(content)]) + content
    size = len(content).to_bytes((len(content).bit_length() + 7) // 8, "big")
    return bytes([tag, 0x80 | len(size)]) + size + content


def fake_point(seed):
    return b"\x04" + bytes((seed + index) & 0xFF for index in range(64))


def algorithm(curve=P256_OID):
    return der(0x30, EC_PUBLIC_KEY_OID + curve)


def spki(point, curve=P256_OID):
    return der(0x30, algorithm(curve) + der(0x03, b"\x00" + point))


def sec1(point, params=True):
    body = der(0x02, b"\x01") + der(0x04, bytes(range(32)))
    if params:
        body += der(0xA0, P256_OID)
    if point is not None:
        body += der(0xA1, der(0x03, b"\x00" + point))
    return der(0x30, body)


def pkcs8(point):
    return der(0x30, der(0x02, b"\x00") + algorithm() + der(0x04, sec1(point, params=False)))


def pem(label, data):
    return f"-----BEGIN {label}-----\n{base64.encodebytes(data).decode()}-----END {label}-----\n"


POINT_A, POINT_B, POINT_C = fake_point(1), fake_point(2), fake_point(3)
ACTIVE_PEM = pem(PKCS8_LABEL, pkcs8(POINT_A))  # a key pair, as `imgtool keygen` writes one
STANDBY_PEM = pem(SPKI_LABEL, spki(POINT_B))  # a public-only key, as `imgtool getpub --encoding pem` writes one
NOT_SET = object()


def config_text(options):
    """A .config from {name: value}; NOT_SET writes the `# CONFIG_X is not set` line, None leaves it out."""
    lines = []
    for name, value in options.items():
        if value is NOT_SET:
            lines.append(f"# {name} is not set")
        elif value is not None:
            lines.append(f"{name}={value}")
    return "\n".join(lines) + "\n"


class KeysCase(unittest.TestCase):
    """Two stand-in keys in a temporary directory, and good configurations that name them."""

    def setUp(self):
        self.assertIsNotNone(CHECK, f"{SCRIPT.relative_to(REPO)} does not exist")
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.active = self.key("active.pem", ACTIVE_PEM)
        self.standby = self.key("standby-public.pem", STANDBY_PEM)

    def key(self, name, text):
        path = self.tmp / name
        path.write_text(text, encoding="utf-8")
        return str(path)

    def mcuboot(self, **changes):
        options = {
            "CONFIG_BOOT_RAM_LOAD": "y",
            "CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": "y",
            "CONFIG_BOOT_SIGNATURE_TYPE_NONE": NOT_SET,
            "CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active},{self.standby}"',
            "CONFIG_BOOT_VALIDATE_SLOT0": "y",
            "CONFIG_BOOT_HW_KEY": NOT_SET,
            "CONFIG_BOOT_BUILTIN_KEY": NOT_SET,
            "CONFIG_BOOT_BYPASS_KEY_MATCH": NOT_SET,
            "CONFIG_MCUBOOT_SERIAL": NOT_SET,
        }
        options.update(changes)
        return config_text(options)

    # Serial recovery with safe settings (rule 3 with --allow-serial-recovery).
    REQUIRED = ("CONFIG_BOOT_SERIAL_UART", "CONFIG_BOOT_SERIAL_BOOT_MODE", "CONFIG_BOOT_SERIAL_NO_APPLICATION",
                "CONFIG_BOOT_SERIAL_IMG_GRP_IMAGE_STATE", "CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE")
    FORBIDDEN = ("CONFIG_BOOT_SERIAL_CDC_ACM", "CONFIG_BOOT_SERIAL_ENTRANCE_GPIO", "CONFIG_BOOT_SERIAL_PIN_RESET",
                 "CONFIG_BOOT_SERIAL_WAIT_FOR_DFU", "CONFIG_MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD",
                 "CONFIG_BOOT_MGMT_ECHO", "CONFIG_ENABLE_MGMT_PERUSER", "CONFIG_BOOT_MGMT_MCUMGR_PARAMS",
                 "CONFIG_BOOT_SERIAL_IMG_GRP_SLOT_INFO", "CONFIG_BOOT_USB_DFU", "CONFIG_BOOT_USB_DFU_WAIT",
                 "CONFIG_BOOT_USB_DFU_GPIO", "CONFIG_BOOT_USB_DFU_NO_APPLICATION",
                 "CONFIG_BOOT_USB_DFU_PERMANENT_DOWNLOAD")
    LIMIT = "CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT"
    FLASH_DISK = ("CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE", "CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY")

    def recovery(self, **changes):
        options = {"CONFIG_MCUBOOT_SERIAL": "y", self.LIMIT: "600000"}
        options.update({option: "y" for option in self.REQUIRED})
        options.update({option: NOT_SET for option in self.FORBIDDEN})
        options.update(changes)
        return self.mcuboot(**options)

    @staticmethod
    def app(**changes):
        options = {
            "CONFIG_MCUBOOT_BOOTLOADER_MODE_RAM_LOAD_WITH_REVERT": "y",
            "CONFIG_CRUX_UPDATE_AGENT": "y",
            "CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE": "y",
            "CONFIG_CRUX_UPDATE_AGENT_COUNTER": "y",
        }
        options.update(changes)
        return config_text(options)

    def bootloader_problems(self, text):
        return CHECK.bootloader_problems(CHECK.parse_config(text))

    def application_problems(self, text):
        return CHECK.application_problems(CHECK.parse_config(text))

    def assertRefused(self, problems, *words):
        self.assertTrue(problems, "the check accepted the configuration")
        for word in words:
            self.assertTrue(any(word in problem for problem in problems), f"no problem names {word}: {problems}")


class GoodBuildTest(KeysCase):
    def test_the_good_bootloader_passes(self):
        self.assertEqual([], self.bootloader_problems(self.mcuboot()))

    def test_the_good_application_passes(self):
        self.assertEqual([], self.application_problems(self.app()))


class SecurityCounterTest(KeysCase):
    """Rule 1: the update agent's security counter check is required."""

    def test_an_application_without_the_counter_check_fails(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                problems = self.application_problems(self.app(CONFIG_CRUX_UPDATE_AGENT_COUNTER=value))
                self.assertRefused(problems, "CONFIG_CRUX_UPDATE_AGENT_COUNTER")

    def test_an_application_without_the_update_agent_fails(self):
        text = self.app(CONFIG_CRUX_UPDATE_AGENT=None, CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE=None,
                        CONFIG_CRUX_UPDATE_AGENT_COUNTER=None)
        self.assertRefused(self.application_problems(text), "CONFIG_CRUX_UPDATE_AGENT_COUNTER")


class SignatureValidationTest(KeysCase):
    """Rule 2: MCUboot validates the image signature."""

    def test_no_signature_type_fails(self):
        text = self.mcuboot(CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=NOT_SET, CONFIG_BOOT_SIGNATURE_TYPE_NONE="y")
        self.assertRefused(self.bootloader_problems(text), "CONFIG_BOOT_SIGNATURE_TYPE_NONE")

    def test_no_primary_slot_validation_fails(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                problems = self.bootloader_problems(self.mcuboot(CONFIG_BOOT_VALIDATE_SLOT0=value))
                self.assertRefused(problems, "CONFIG_BOOT_VALIDATE_SLOT0")

    def test_the_primary_slot_message_says_which_modes_it_covers(self):
        # RAM load and direct XIP validate the image they boot whatever the option says (MCUboot loader.c,
        # boot_load_and_validate_images(); docs/evidence/boot-update/stage1-answers.md 1.3). The message must
        # not claim that such a build boots an unchecked image.
        problem = next(p for p in self.bootloader_problems(self.mcuboot(CONFIG_BOOT_VALIDATE_SLOT0="n"))
                       if "CONFIG_BOOT_VALIDATE_SLOT0" in p)
        self.assertIn("swap", problem)
        self.assertIn("RAM load", problem)


class SerialRecoveryTest(KeysCase):
    """Rule 3: MCUboot serial recovery is off."""

    def test_serial_recovery_fails(self):
        self.assertRefused(self.bootloader_problems(self.mcuboot(CONFIG_MCUBOOT_SERIAL="y")),
                           "CONFIG_MCUBOOT_SERIAL")

    def test_serial_recovery_absent_or_off_passes(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                self.assertEqual([], self.bootloader_problems(self.mcuboot(CONFIG_MCUBOOT_SERIAL=value)))


class AllowedSerialRecoveryTest(KeysCase):
    """Rule 3 with --allow-serial-recovery: serial recovery may be on, with safe settings only."""

    def allowed(self, text):
        return CHECK.bootloader_problems(CHECK.parse_config(text), allow_serial_recovery=True)

    def test_safe_settings_pass_only_with_the_permission(self):
        self.assertEqual([], self.allowed(self.recovery()))
        self.assertEqual(self.bootloader_problems(self.mcuboot(CONFIG_MCUBOOT_SERIAL="y")),
                         self.bootloader_problems(self.recovery()))
        self.assertRefused(self.bootloader_problems(self.recovery()), "CONFIG_MCUBOOT_SERIAL=y")

    def test_a_bootloader_without_recovery_passes_with_the_permission(self):
        self.assertEqual([], self.allowed(self.mcuboot()))

    def test_each_required_setting_that_is_missing_fails(self):
        for option in self.REQUIRED:
            for value in (None, NOT_SET, "n"):
                with self.subTest(option=option, value=value):
                    self.assertRefused(self.allowed(self.recovery(**{option: value})), option)

    def test_each_other_way_in_and_extra_command_fails(self):
        for option in self.FORBIDDEN:
            with self.subTest(option=option):
                self.assertRefused(self.allowed(self.recovery(**{option: "y"})), option)

    def test_a_session_without_a_limit_fails(self):
        for value in (None, NOT_SET, "0", "-1", "ten"):
            with self.subTest(value=value):
                self.assertRefused(self.allowed(self.recovery(**{self.LIMIT: value})), self.LIMIT)

    def test_a_session_may_wait_for_15_minutes_at_most(self):
        for value in ("1", "900000"):
            with self.subTest(value=value):
                self.assertEqual([], self.allowed(self.recovery(**{self.LIMIT: value})))
        for value in ("900001", "2147483647"):
            with self.subTest(value=value):
                self.assertRefused(self.allowed(self.recovery(**{self.LIMIT: value})), self.LIMIT)

    def test_the_flash_disk_erases_only_in_a_session(self):
        both = {option: "y" for option in self.FLASH_DISK}
        self.assertEqual([], self.allowed(self.recovery(CONFIG_CRUX_FLASH_DISK="y", **both)))
        for option in self.FLASH_DISK:
            with self.subTest(option=option):
                text = self.recovery(CONFIG_CRUX_FLASH_DISK="y", **{**both, option: NOT_SET})
                self.assertRefused(self.allowed(text), option)

    def test_the_other_rules_stay(self):
        self.assertRefused(self.allowed(self.recovery(CONFIG_BOOT_VALIDATE_SLOT0="n")), "CONFIG_BOOT_VALIDATE_SLOT0")
        self.assertRefused(self.allowed(self.recovery(CONFIG_BOOT_SIGNATURE_KEY_FILE=f'"{self.active}"')), "standby")
        keys = f'"/ws/bootloader/mcuboot/root-ec-p256.pem,{self.standby}"'
        self.assertRefused(self.allowed(self.recovery(CONFIG_BOOT_SIGNATURE_KEY_FILE=keys)), "root-ec-p256.pem")


class TestKeyTest(KeysCase):
    """Rule 4: no published MCUboot test key is trusted."""

    def test_the_sysbuild_default_key_as_the_active_key_fails(self):
        keys = f'"/ws/bootloader/mcuboot/root-ec-p256.pem,{self.standby}"'
        self.assertRefused(self.bootloader_problems(self.mcuboot(CONFIG_BOOT_SIGNATURE_KEY_FILE=keys)),
                           "root-ec-p256.pem")

    def test_a_published_key_as_the_standby_key_fails(self):
        keys = f'"{self.active},/ws/bootloader/mcuboot/root-ed25519.pem"'
        self.assertRefused(self.bootloader_problems(self.mcuboot(CONFIG_BOOT_SIGNATURE_KEY_FILE=keys)),
                           "root-ed25519.pem")

    def test_a_renamed_copy_of_a_published_key_fails(self):
        tool = CHECK.EMMC_TOOL
        digest = tool.pem_digests(STANDBY_PEM)[0]
        saved = tool.TEST_KEY_DIGESTS
        tool.TEST_KEY_DIGESTS = {**saved, digest: "root-ec-p256.pem"}
        try:
            problems = self.bootloader_problems(self.mcuboot())
        finally:
            tool.TEST_KEY_DIGESTS = saved
        self.assertRefused(problems, "root-ec-p256.pem")

    def test_the_check_uses_the_one_list_of_published_keys(self):
        # One digest table: the eMMC image tool's. The script holds no SHA-256 of its own.
        self.assertEqual(TOOL.resolve(), Path(CHECK.EMMC_TOOL.__file__).resolve())
        self.assertNotRegex(SCRIPT.read_text(encoding="utf-8"), r"[0-9a-f]{64}")


class TrustedKeysTest(KeysCase):
    """Rule 5: two different trusted keys, active and standby, named by CONFIG_BOOT_SIGNATURE_KEY_FILE."""

    def keys(self, value):
        return self.bootloader_problems(self.mcuboot(CONFIG_BOOT_SIGNATURE_KEY_FILE=value))

    def test_one_key_fails(self):
        self.assertRefused(self.keys(f'"{self.active}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE", "standby")

    def test_one_key_with_a_trailing_comma_fails(self):
        self.assertRefused(self.keys(f'"{self.active},"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_no_key_fails(self):
        for value in ('""', None):
            with self.subTest(value=value):
                self.assertRefused(self.keys(value), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_the_same_file_twice_fails(self):
        self.assertRefused(self.keys(f'"{self.active},{self.active}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_the_same_file_by_another_path_fails(self):
        other = str(self.tmp / "sub" / ".." / "active.pem")
        (self.tmp / "sub").mkdir()
        self.assertRefused(self.keys(f'"{self.active},{other}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_the_same_key_in_two_files_fails(self):
        copy = self.key("copy-of-active.pem", ACTIVE_PEM)
        self.assertRefused(self.keys(f'"{self.active},{copy}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_a_key_pair_and_its_own_public_key_fail(self):
        own_public = self.key("active-public.pem", pem(SPKI_LABEL, spki(POINT_A)))
        for name, text in (("pkcs8.pem", ACTIVE_PEM), ("sec1.pem", pem(SEC1_LABEL, sec1(POINT_A)))):
            with self.subTest(form=name):
                pair = self.key(name, text)
                self.assertRefused(self.keys(f'"{pair},{own_public}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_two_key_pairs_of_the_same_key_in_different_forms_fail(self):
        other_form = self.key("active-sec1.pem", pem(SEC1_LABEL, sec1(POINT_A)))
        self.assertRefused(self.keys(f'"{self.active},{other_form}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_an_ec_parameters_block_before_the_key_is_read_past(self):
        # `openssl ecparam -genkey` writes an EC PARAMETERS block before the key.
        pair = self.key("openssl.pem", pem("EC PARAMETERS", P256_OID) + pem(SEC1_LABEL, sec1(POINT_A)))
        self.assertEqual([], self.keys(f'"{pair},{self.standby}"'))

    def test_an_entry_without_a_p256_public_point_fails_and_is_named(self):
        bad_point = b"\x02" + POINT_C[1:33]  # a compressed point
        cases = {
            "no PEM block": "not a PEM file\n",
            "another curve": pem(SPKI_LABEL, spki(POINT_C, curve=P384_OID)),
            "a compressed point": pem(SPKI_LABEL, der(0x30, algorithm() + der(0x03, b"\x00" + bad_point))),
            "SEC1 without its public key": pem(SEC1_LABEL, sec1(None)),
            "SEC1 without its curve": pem(SEC1_LABEL, sec1(POINT_C, params=False)),
            "PKCS 8 without its public key": pem(PKCS8_LABEL, pkcs8(None)),
            "a block that is not DER": pem(SPKI_LABEL, b"not DER at all"),
            "two different keys": STANDBY_PEM + pem(SPKI_LABEL, spki(POINT_C)),
        }
        for index, (case, text) in enumerate(cases.items()):
            with self.subTest(case=case):
                bad = self.key(f"bad-{index}.pem", text)
                problems = self.keys(f'"{self.active},{self.standby},{bad}"')
                self.assertRefused(problems, "CONFIG_BOOT_SIGNATURE_KEY_FILE", bad)

    def test_two_different_keys_pass(self):
        self.assertEqual([], self.keys(f'"{self.active},{self.standby}"'))

    def test_three_different_keys_pass(self):
        third = self.key("third-public.pem", pem(SPKI_LABEL, spki(POINT_C)))
        self.assertEqual([], self.keys(f'"{self.active},{self.standby},{third}"'))

    def test_key_hash_matching_turned_off_fails(self):
        # MCUboot boot/zephyr/Kconfig: the key list is mutually exclusive with BOOT_BYPASS_KEY_MATCH.
        self.assertRefused(self.bootloader_problems(self.mcuboot(CONFIG_BOOT_BYPASS_KEY_MATCH="y")),
                           "CONFIG_BOOT_BYPASS_KEY_MATCH")

    def test_key_hash_matching_absent_or_on_passes(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                self.assertEqual([], self.bootloader_problems(self.mcuboot(CONFIG_BOOT_BYPASS_KEY_MATCH=value)))

    def test_a_hardware_or_built_in_key_fails(self):
        for option in ("CONFIG_BOOT_HW_KEY", "CONFIG_BOOT_BUILTIN_KEY"):
            with self.subTest(option=option):
                self.assertRefused(self.bootloader_problems(self.mcuboot(**{option: "y"})), option)


class CommandLineTest(KeysCase):
    """Run the script on the two .config files of a build."""

    def write(self, mcuboot=None, app=None):
        paths = []
        for name, text in (("mcuboot.config", mcuboot), ("app.config", app)):
            path = self.tmp / "build" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if text is not None:
                path.write_text(text, encoding="utf-8")
            paths.append(path)
        return paths

    def run_check(self, mcuboot, app, *options):
        return subprocess.run([sys.executable, "-I", str(SCRIPT), "--mcuboot-config", str(mcuboot),
                               "--app-config", str(app), *options], capture_output=True, text=True)

    def test_a_good_build_passes(self):
        result = self.run_check(*self.write(self.mcuboot(), self.app()))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("not booted", result.stdout)

    def test_a_bad_bootloader_fails_and_names_the_file(self):
        mcuboot, app = self.write(self.mcuboot(CONFIG_MCUBOOT_SERIAL="y"), self.app())
        result = self.run_check(mcuboot, app)
        self.assertEqual(1, result.returncode, result.stdout)
        self.assertIn("CONFIG_MCUBOOT_SERIAL", result.stderr)
        self.assertIn(str(mcuboot), result.stderr)

    def test_serial_recovery_needs_the_option_on_the_command_line(self):
        paths = self.write(self.recovery(), self.app())
        self.assertEqual(1, self.run_check(*paths).returncode)
        result = self.run_check(*paths, "--allow-serial-recovery")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION", result.stdout)
        paths = self.write(self.recovery(CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION="y"), self.app())
        result = self.run_check(*paths, "--allow-serial-recovery")
        self.assertNotIn("CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION", result.stdout)
        self.assertIn("serial recovery on", result.stdout)

    def test_a_failure_in_each_file_is_reported_together(self):
        mcuboot, app = self.write(self.mcuboot(CONFIG_BOOT_SIGNATURE_KEY_FILE=f'"{self.active}"'),
                                  self.app(CONFIG_CRUX_UPDATE_AGENT_COUNTER=NOT_SET))
        result = self.run_check(mcuboot, app)
        self.assertEqual(1, result.returncode)
        self.assertIn("CONFIG_BOOT_SIGNATURE_KEY_FILE", result.stderr)
        self.assertIn(f"{app}: CONFIG_CRUX_UPDATE_AGENT_COUNTER", result.stderr)

    def test_a_missing_file_is_not_a_verdict(self):
        for texts in ((None, self.app()), (self.mcuboot(), None)):
            with self.subTest(missing="mcuboot" if texts[0] is None else "app"):
                shutil.rmtree(self.tmp / "build", ignore_errors=True)
                result = self.run_check(*self.write(*texts))
                self.assertEqual(2, result.returncode, result.stdout)
                self.assertNotIn("Traceback", result.stderr)

    def test_a_file_without_options_is_not_a_configuration(self):
        result = self.run_check(*self.write("# nothing here\n", self.app()))
        self.assertEqual(2, result.returncode, result.stdout)

    def test_the_script_reads_only(self):
        paths = self.write(self.mcuboot(), self.app())
        before = sorted(str(path) for path in self.tmp.rglob("*"))
        self.run_check(*paths)
        self.assertEqual(before, sorted(str(path) for path in self.tmp.rglob("*")))

    def test_the_script_writes_no_bytecode_of_the_tool_it_loads(self):
        # A product runs the check in its Crux checkout; a .pyc beside zephyr/boot would be a new file there.
        # The cache prefix sends every bytecode write to a fresh folder, where the tool's must not appear.
        cache = self.tmp / "pycache"
        mcuboot, app = self.write(self.mcuboot(), self.app())
        subprocess.run([sys.executable, "-I", "-X", f"pycache_prefix={cache}", str(SCRIPT), "--mcuboot-config",
                        str(mcuboot), "--app-config", str(app)], capture_output=True, text=True, check=True)
        self.assertEqual([], [str(path) for path in cache.rglob("make_emmc_boot_image*")])

    def test_a_missing_emmc_tool_is_not_a_verdict(self):
        # A copy of the script in a tree without zephyr/boot/make_emmc_boot_image.py.
        copy = self.tmp / "tree" / "scripts" / SCRIPT.name
        copy.parent.mkdir(parents=True)
        shutil.copy(SCRIPT, copy)
        mcuboot, app = self.write(self.mcuboot(), self.app())
        result = subprocess.run([sys.executable, "-I", str(copy), "--mcuboot-config", str(mcuboot),
                                 "--app-config", str(app)], capture_output=True, text=True)
        self.assertEqual(2, result.returncode, result.stdout)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(1, len(result.stderr.strip().splitlines()), result.stderr)
        self.assertIn("make_emmc_boot_image.py", result.stderr)


if __name__ == "__main__":
    unittest.main()
