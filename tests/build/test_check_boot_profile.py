#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-boot-profile.py, which judges a product build against a named boot profile.

The check reads the resolved `.config` of MCUboot and of the application, the MCUboot ELF and, optionally, the
eMMC boot image or signed binary made from it. The profile named by --profile lists the settings it forbids and
requires, the existing secure-boot rules it applies, and its key rules. The profiles are `bench`,
`qualification`, `with-serial-recovery`, `shipping` and `shipping-with-serial-recovery`.

The bench profile fails a build with
* MCUboot serial recovery (CONFIG_MCUBOOT_SERIAL and the options of Kconfig.serial_recovery),
* a Zephyr shell in MCUboot or in the application (CONFIG_SHELL; the Zephyr shell has no login, and the Crux
  console with its login is CONFIG_CRUX_CLI_CONSOLE),
* signature validation off (CONFIG_BOOT_SIGNATURE_TYPE_NONE=y, or CONFIG_BOOT_VALIDATE_SLOT0 not y), or a
  signature type other than CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256 (the choice BOOT_SIGNATURE_TYPE of MCUboot
  boot/zephyr/Kconfig), because the key scan reads P-256 keys only,
* a key file that gives no single ECDSA P-256 public key, so it cannot be checked for a development key,
* hardware downgrade prevention on (CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION),
* gate G8 off (CONFIG_CRUX_UPDATE_AGENT_COUNTER not y),
* a published MCUboot test key or a development key named in the MCUboot .config or embedded in an MCUboot
  image.

The qualification profile fails a build for each of these reasons, and also with
* MCUboot's fault-injection hardening at any level but medium (CONFIG_BOOT_FIH_PROFILE_MEDIUM not y),
* fewer than two different trusted keys (rule "trusted-keys": the active and the standby key).

The shipping profile has the rules of the qualification profile without the hardening level, which it does not
judge until the start time is measured. It also fails a build whose application is a development image, holds the
update agent's service or manufacturing functions, or can write an image through MCUmgr or USB DFU, and an
application configuration without CONFIG_CRUX_MODULE=y, as most source files are. The shipping-with-serial-recovery
profile has the rules of with-serial-recovery and of shipping, and fails a build whose MCUboot does not check the
security counter in the store that the application uses. It is marked not yet defined, so the check refuses it,
until the zcbor pin in west.yml has a nesting limit (GHSA-jchr-4hhc-j9gj). Its rules are tested in a copy that is
marked defined.

Sources read for the option names, at the pins of west.yml (MCUboot d7a6b3d9, Zephyr 41d10b59):
* MCUboot boot/zephyr/Kconfig: MCUBOOT_HW_DOWNGRADE_PREVENTION ("HW based downgrade prevention"); no symbol of
  that file names a shell. The choice BOOT_FAULT_INJECTION_HARDENING_PROFILE: BOOT_FIH_PROFILE_OFF (the default),
  _LOW, _MEDIUM and _HIGH.
* MCUboot boot/zephyr/Kconfig.serial_recovery: MCUBOOT_SERIAL and the BOOT_SERIAL_*, BOOT_MGMT_* and
  ENABLE_MGMT_PERUSER options.
* Zephyr subsys/shell/Kconfig: SHELL ("Shell"); it defines no login.
* MCUboot scripts/imgtool/keys/general.py and ecdsa.py: `getpub` writes get_public_bytes() as a C array, and for
  ECDSA that is the DER SubjectPublicKeyInfo.
* Zephyr subsys/mgmt/mcumgr/grp/img_mgmt/Kconfig: MCUMGR_GRP_IMG; subsys/usb/device_next/class/Kconfig.dfu:
  USBD_DFU; subsys/usb/device/class/dfu/Kconfig: USB_DFU_CLASS.
* zephyr/Kconfig in this repository: CRUX_MODULE, CRUX_CLI_CONSOLE (the serial console with its login),
  CRUX_UPDATE_AGENT_COUNTER, CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH, and the options whose help keeps them out of a shipped image:
  CRUX_DEVELOPMENT_IMAGE, CRUX_UPDATE_AGENT_SERVICE and CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING.
* zephyr/boot/counter/Kconfig in this repository: CRUX_BOOT_COUNTER_FROM_AGENT_STORE.

The keys and images here are stand-ins around fixed fake bytes, written to a temporary directory: no key is
generated or stored, and the development-key digests are fake. The standard library only.
"""
import base64
import contextlib
import hashlib
import importlib.util
import io
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/check-boot-profile.py"
PROFILES = REPO / "zephyr/boot/profiles"


def load_check():
    if not SCRIPT.is_file():
        return None
    spec = importlib.util.spec_from_file_location("check_boot_profile", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


CHECK = load_check()

EC_PUBLIC_KEY_OID = bytes.fromhex("06072a8648ce3d0201")
P256_OID = bytes.fromhex("06082a8648ce3d030107")
PKCS8_LABEL = "PRIVATE" + " KEY"  # joined at run time, so secret scanners do not read a stand-in as a key
SPKI_LABEL = "PUBLIC KEY"


def der(tag, content):
    if len(content) < 0x80:
        return bytes([tag, len(content)]) + content
    size = len(content).to_bytes((len(content).bit_length() + 7) // 8, "big")
    return bytes([tag, 0x80 | len(size)]) + size + content


def fake_point(seed):
    """0x04 and 64 counting bytes: not a point on the curve."""
    return b"\x04" + bytes((seed + index) & 0xFF for index in range(64))


def spki(point):
    return der(0x30, der(0x30, EC_PUBLIC_KEY_OID + P256_OID) + der(0x03, b"\x00" + point))


def sec1(point):
    return der(0x30, der(0x02, b"\x01") + der(0x04, bytes(range(32))) + der(0xA1, der(0x03, b"\x00" + point)))


def pkcs8(point):
    return der(0x30, der(0x02, b"\x00") + der(0x30, EC_PUBLIC_KEY_OID + P256_OID) + der(0x04, sec1(point)))


def pem(label, data):
    return f"-----BEGIN {label}-----\n{base64.encodebytes(data).decode()}-----END {label}-----\n"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


POINT_A, POINT_B, POINT_DEV = fake_point(1), fake_point(2), fake_point(9)
NOT_SET = object()


def config_text(options):
    lines = []
    for name, value in options.items():
        if value is NOT_SET:
            lines.append(f"# {name} is not set")
        elif value is not None:
            lines.append(f"{name}={value}")
    return "\n".join(lines) + "\n"


def elf_file(body, elf_class=1, order="<", programs=0, sections=1):
    """An ELF header (System V gABI, ELF32 or ELF64, either byte order), body, then zeroed program and section
    header tables."""
    wide = elf_class == 2
    ehsize, phentsize, shentsize = (64, 56, 64) if wide else (52, 32, 40)
    phoff = ehsize + len(body) if programs else 0
    shoff = ehsize + len(body) + programs * phentsize if sections else 0
    ident = b"\x7fELF" + bytes([elf_class, 1 if order == "<" else 2, 1]) + bytes(9)
    address = "Q" if wide else "I"
    header = ident + struct.pack(f"{order}HHI{address * 3}IHHHHHH", 2, 40, 1, 0, phoff, shoff, 0, ehsize,
                                 phentsize, programs, shentsize, sections, 0)
    return header + body + bytes(programs * phentsize + sections * shentsize)


def elf_bytes(*keys):
    """An ELF32 file holding each embedded key as the C array of `imgtool getpub` places it."""
    body = b""
    for key in keys:
        body += b"\x04\x00\x11" * 7 + key + bytes(13)
    return elf_file(body)


class ProfileCase(unittest.TestCase):
    """A good bench build in a temporary directory: two stand-in keys, both .config files, an ELF holding the
    two public keys, and a development-key digest file that names a third key."""

    profile = "bench"

    def setUp(self):
        self.assertIsNotNone(CHECK, f"{SCRIPT.relative_to(REPO)} does not exist")
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.active = self.write("active.pem", pem(PKCS8_LABEL, pkcs8(POINT_A)))
        self.standby = self.write("standby-public.pem", pem(SPKI_LABEL, spki(POINT_B)))
        self.dev_digests = self.write("dev-digests.txt", f"# development keys\n{sha256(POINT_DEV)} dev-point\n"
                                                         f"{sha256(spki(POINT_DEV))} dev-spki\n")
        self.mcuboot_options = {
            "CONFIG_BOOT_RAM_LOAD": "y",
            "CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": "y",
            "CONFIG_BOOT_SIGNATURE_TYPE_NONE": NOT_SET,
            "CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active},{self.standby}"',
            "CONFIG_BOOT_VALIDATE_SLOT0": "y",
            "CONFIG_MCUBOOT_SERIAL": NOT_SET,
            "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION": NOT_SET,
            "CONFIG_SHELL": NOT_SET,
        }
        self.app_options = {
            "CONFIG_CRUX_MODULE": "y",
            "CONFIG_CRUX_UPDATE_AGENT": "y",
            "CONFIG_CRUX_UPDATE_AGENT_COUNTER": "y",
            "CONFIG_CRUX_CLI": "y",
            "CONFIG_CRUX_ACCESS": "y",
            "CONFIG_CRUX_CLI_CONSOLE": "y",
            "CONFIG_SHELL": NOT_SET,
        }

    def write(self, name, content):
        path = self.tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(content, bytes):
            path.write_bytes(content)
        else:
            path.write_text(content, encoding="utf-8")
        return str(path)

    def arguments(self, profile=NOT_SET, mcuboot=None, app=None, elf=None, images=(), dev=True, extra=()):
        profile = self.profile if profile is NOT_SET else profile
        mcuboot_path = self.write("build/mcuboot.config", config_text({**self.mcuboot_options, **(mcuboot or {})}))
        app_path = self.write("build/app.config", config_text({**self.app_options, **(app or {})}))
        elf_path = self.write("build/zephyr.elf", elf if elf is not None else elf_bytes(spki(POINT_A),
                                                                                     spki(POINT_B)))
        argv = [] if profile is None else ["--profile", profile]
        argv += ["--mcuboot-config", mcuboot_path, "--app-config", app_path, "--mcuboot-elf", elf_path]
        for index, image in enumerate(images):
            argv += ["--mcuboot-image", self.write(f"build/image-{index}.bin", image)]
        if dev:
            argv += ["--development-key-digests", self.dev_digests]
        return argv + list(extra)

    def run_main(self, argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = CHECK.main(argv)
            except SystemExit as exit_:
                code = exit_.code
        return code, out.getvalue(), err.getvalue()

    def assertVerdict(self, expected, argv, *words):
        code, out, err = self.run_main(argv)
        self.assertEqual(expected, code, f"stdout: {out}\nstderr: {err}")
        for word in words:
            self.assertIn(word, err)
        self.assertNotIn("Traceback", err)
        return err


class BenchPassTest(ProfileCase):
    def test_the_bench_fixture_build_passes(self):
        code, out, err = self.run_main(self.arguments())
        self.assertEqual(0, code, err)
        self.assertIn("bench", out)
        self.assertIn("not booted", out)

    def test_the_bench_fixture_build_with_an_emmc_image_passes(self):
        image = bytes(0x400) + elf_bytes(spki(POINT_A), spki(POINT_B))[4:]
        self.assertVerdict(0, self.arguments(images=[image]))

    def test_the_crux_console_with_its_login_passes(self):
        self.assertVerdict(0, self.arguments(app={"CONFIG_CRUX_CLI_CONSOLE": "y"}))


class BenchForbiddenTest(ProfileCase):
    """One test per forbidden item of the bench profile."""

    def test_serial_recovery_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_MCUBOOT_SERIAL": "y"}), "CONFIG_MCUBOOT_SERIAL")

    def test_each_serial_recovery_option_fails(self):
        for option in ("CONFIG_BOOT_SERIAL_UART", "CONFIG_BOOT_SERIAL_CDC_ACM",
                       "CONFIG_MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD", "CONFIG_BOOT_SERIAL_WAIT_FOR_DFU",
                       "CONFIG_BOOT_SERIAL_BOOT_MODE", "CONFIG_BOOT_SERIAL_NO_APPLICATION",
                       "CONFIG_BOOT_SERIAL_PIN_RESET", "CONFIG_BOOT_SERIAL_ENTRANCE_GPIO",
                       "CONFIG_BOOT_MGMT_ECHO", "CONFIG_ENABLE_MGMT_PERUSER"):
            with self.subTest(option=option):
                self.assertVerdict(1, self.arguments(mcuboot={option: "y"}), option)

    def test_usb_dfu_in_mcuboot_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_USB_DFU": "y"}), "CONFIG_BOOT_USB_DFU")

    def test_the_firmware_loader_in_mcuboot_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_FIRMWARE_LOADER": "y"}),
                           "CONFIG_BOOT_FIRMWARE_LOADER")

    def test_a_shell_in_mcuboot_fails(self):
        err = self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_SHELL": "y"}), "CONFIG_SHELL")
        self.assertIn("mcuboot.config", err)

    def test_a_shell_without_login_in_the_application_fails(self):
        err = self.assertVerdict(1, self.arguments(app={"CONFIG_SHELL": "y"}), "CONFIG_SHELL")
        self.assertIn("app.config", err)

    def test_no_signature_type_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": NOT_SET,
                                                      "CONFIG_BOOT_SIGNATURE_TYPE_NONE": "y"}),
                           "CONFIG_BOOT_SIGNATURE_TYPE_NONE")

    def test_a_signature_type_other_than_ecdsa_p256_fails(self):
        # The key scan reads P-256 keys only, so the profile admits only the signature type it can scan.
        for option in ("CONFIG_BOOT_SIGNATURE_TYPE_RSA", "CONFIG_BOOT_SIGNATURE_TYPE_ED25519"):
            with self.subTest(option=option):
                self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": NOT_SET,
                                                              option: "y"}),
                                   "CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256")

    def test_a_config_with_no_signature_type_at_all_fails(self):
        # Only CONFIG_BOOT_VALIDATE_SLOT0=y: no type is chosen, not even CONFIG_BOOT_SIGNATURE_TYPE_NONE.
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": None,
                                                      "CONFIG_BOOT_SIGNATURE_TYPE_NONE": None}),
                           "CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256")

    def test_no_primary_slot_validation_fails(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_VALIDATE_SLOT0": value}),
                                   "CONFIG_BOOT_VALIDATE_SLOT0")

    def test_hardware_downgrade_prevention_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION": "y"}),
                           "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION")

    def test_gate_g8_off_fails(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                self.assertVerdict(1, self.arguments(app={"CONFIG_CRUX_UPDATE_AGENT_COUNTER": value}),
                                   "CONFIG_CRUX_UPDATE_AGENT_COUNTER")


class SerialRecoveryProfileTest(ProfileCase):
    """with-serial-recovery: the bench rules, with MCUboot's serial recovery on and only its safe settings."""

    NAME = "with-serial-recovery"
    REQUIRED = ("CONFIG_MCUBOOT_SERIAL", "CONFIG_BOOT_SERIAL_UART", "CONFIG_BOOT_SERIAL_BOOT_MODE",
                "CONFIG_BOOT_SERIAL_NO_APPLICATION", "CONFIG_BOOT_SERIAL_IMG_GRP_IMAGE_STATE",
                "CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE")
    USB_DFU_AND_COMMANDS = ("CONFIG_BOOT_USB_DFU", "CONFIG_BOOT_USB_DFU_WAIT", "CONFIG_BOOT_USB_DFU_GPIO",
                            "CONFIG_BOOT_USB_DFU_NO_APPLICATION", "CONFIG_BOOT_USB_DFU_PERMANENT_DOWNLOAD",
                            "CONFIG_BOOT_MGMT_MCUMGR_PARAMS", "CONFIG_BOOT_SERIAL_IMG_GRP_SLOT_INFO")

    def rules(self, name):
        path = PROFILES / f"{name}.json"
        self.assertTrue(path.is_file(), f"{path.name} does not exist")
        return json.loads(path.read_text(encoding="utf-8"))

    def recovery(self, **changes):
        return self.arguments(profile=self.NAME, mcuboot={**{option: "y" for option in self.REQUIRED}, **changes})

    def test_a_build_with_safe_recovery_passes_this_profile_and_not_bench(self):
        self.assertVerdict(0, self.recovery())
        argv = self.arguments(mcuboot={option: "y" for option in self.REQUIRED})
        self.assertVerdict(1, argv, "CONFIG_MCUBOOT_SERIAL")

    def test_each_missing_setting_fails(self):
        for option in self.REQUIRED + ("CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256",):
            with self.subTest(option=option):
                self.assertVerdict(1, self.recovery(**{option: "n"}), option)

    def test_each_forbidden_setting_fails(self):
        for option in self.rules(self.NAME)["mcuboot"]["forbidden"]:
            with self.subTest(option=option):
                self.assertVerdict(1, self.recovery(**{option: "y"}), option)

    def test_usb_dfu_and_the_commands_that_recovery_does_not_need_fail(self):
        for option in self.USB_DFU_AND_COMMANDS:
            with self.subTest(option=option):
                self.assertVerdict(1, self.recovery(**{option: "y"}), option)

    def test_it_differs_from_bench_only_in_what_recovery_needs(self):
        """MCUboot's own counter check may be on or off here: a shipped unit with recovery needs it on."""
        bench, recovery = self.rules("bench"), self.rules(self.NAME)
        self.assertEqual({"CONFIG_BOOT_SERIAL_UART", "CONFIG_BOOT_SERIAL_BOOT_MODE",
                          "CONFIG_BOOT_SERIAL_NO_APPLICATION", "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION"},
                         set(bench["mcuboot"]["forbidden"]) - set(recovery["mcuboot"]["forbidden"]))
        self.assertEqual({"serial-recovery"}, set(bench["checks"]) - set(recovery["checks"]))
        for part in ("application", "keys"):
            self.assertEqual(bench[part], recovery[part])

    def test_it_has_every_rule_of_the_settings_check(self):
        rules, settings = self.rules(self.NAME)["mcuboot"], CHECK.SETTINGS
        self.assertEqual(set(), set(settings.RECOVERY_REQUIRED) - set(rules["required"]))
        self.assertEqual(set(), set(settings.RECOVERY_FORBIDDEN) - set(rules["forbidden"]))


class KeyTest(ProfileCase):
    """Published MCUboot test keys and development keys, in the .config key list and in the images."""

    def test_a_development_key_in_the_elf_only_fails(self):
        err = self.assertVerdict(1, self.arguments(elf=elf_bytes(spki(POINT_A), spki(POINT_DEV))), "development")
        self.assertIn("zephyr.elf", err)

    def test_a_development_key_as_a_raw_point_in_the_elf_fails(self):
        self.assertVerdict(1, self.arguments(elf=elf_bytes(spki(POINT_A), POINT_DEV)), "development")

    def test_a_development_key_in_the_emmc_image_only_fails(self):
        image = bytes(0x400) + spki(POINT_DEV)
        err = self.assertVerdict(1, self.arguments(images=[image]), "development")
        self.assertIn("image-0.bin", err)

    def test_a_development_key_in_the_config_only_fails(self):
        for name, text in (("dev-pair.pem", pem(PKCS8_LABEL, pkcs8(POINT_DEV))),
                           ("dev-public.pem", pem(SPKI_LABEL, spki(POINT_DEV)))):
            with self.subTest(form=name):
                dev = self.write(name, text)
                err = self.assertVerdict(1, self.arguments(
                    mcuboot={"CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active},{dev}"'}), "development")
                self.assertIn("CONFIG_BOOT_SIGNATURE_KEY_FILE", err)

    def test_a_development_key_named_by_the_digest_of_its_der_fails(self):
        dev_der = pkcs8(POINT_DEV)
        dev = self.write("dev-pair.pem", pem(PKCS8_LABEL, dev_der))
        self.dev_digests = self.write("der-digests.txt", f"{sha256(dev_der).upper()}\n")
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active},{dev}"'}),
                           "development")

    def test_a_key_file_whose_public_key_cannot_be_read_fails(self):
        # Development keys are listed by their public key, so a key file that gives no one public point cannot
        # be cleared: the development key may be in it.
        for name, text, reason in (
                ("two-keys.pem", pem(PKCS8_LABEL, pkcs8(POINT_DEV)) + pem(SPKI_LABEL, spki(POINT_A)),
                 "more than one key"),
                ("broken.pem", pem(SPKI_LABEL, b"\x30\x03\x02\x01\x00"), "no ECDSA P-256 public key")):
            with self.subTest(form=name):
                path = self.write(name, text)
                for option in ("CONFIG_BOOT_SIGNATURE_KEY_FILE", "CONFIG_BOOT_ENCRYPTION_KEY_FILE"):
                    keys = f'"{self.active},{path}"' if option == "CONFIG_BOOT_SIGNATURE_KEY_FILE" else f'"{path}"'
                    err = self.assertVerdict(1, self.arguments(mcuboot={option: keys}), option, name, reason)
                    self.assertIn("development", err)

    def test_which_digest_finds_a_development_key_in_the_elf_only(self):
        # The documented limit: a digest of the private key's DER matches only a .config key file that holds that
        # same private key. The scan sees public keys only, so list a key by its public key or point.
        elf = elf_bytes(spki(POINT_A), spki(POINT_DEV))
        self.dev_digests = self.write("private-der.txt", f"{sha256(pkcs8(POINT_DEV))} private DER only\n")
        self.assertVerdict(0, self.arguments(elf=elf))
        for name, digest in (("SPKI DER", sha256(spki(POINT_DEV))), ("point", sha256(POINT_DEV))):
            with self.subTest(digest=name):
                self.dev_digests = self.write("public.txt", f"{digest} {name}\n")
                self.assertVerdict(1, self.arguments(elf=elf), "development", "zephyr.elf")

    def test_the_digest_option_says_to_list_the_public_key(self):
        code, out, _ = self.run_main(["--help"])
        self.assertEqual(0, code)
        self.assertIn("public key", " ".join(out.split()))

    def test_a_published_test_key_in_the_elf_fails(self):
        tool = CHECK.EMMC_TOOL
        saved = tool.TEST_KEY_DIGESTS
        tool.TEST_KEY_DIGESTS = {**saved, sha256(spki(POINT_B)): "public key of root-ec-p256.pem"}
        try:
            # The .config names the stand-in by its own path; only the image scan can see it.
            err = self.assertVerdict(1, self.arguments(mcuboot={
                "CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active}"'}), "root-ec-p256.pem")
        finally:
            tool.TEST_KEY_DIGESTS = saved
        self.assertIn("zephyr.elf", err)

    def test_a_published_test_key_in_the_config_fails(self):
        keys = f'"/ws/bootloader/mcuboot/root-ec-p256.pem,{self.standby}"'
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_KEY_FILE": keys}), "root-ec-p256.pem")

    def test_the_check_holds_no_digest_of_its_own(self):
        self.assertNotRegex(SCRIPT.read_text(encoding="utf-8"), r"[0-9a-f]{64}")
        for path in PROFILES.glob("*.json"):
            self.assertNotRegex(path.read_text(encoding="utf-8"), r"[0-9a-fA-F]{64}", path.name)


class QualificationCase(ProfileCase):
    """The same build with MCUboot's fault-injection hardening at medium, judged by the qualification profile."""

    profile = "qualification"

    def setUp(self):
        super().setUp()
        self.mcuboot_options.update({"CONFIG_BOOT_FIH_PROFILE_OFF": NOT_SET, "CONFIG_BOOT_FIH_PROFILE_LOW": NOT_SET,
                                     "CONFIG_BOOT_FIH_PROFILE_MEDIUM": "y", "CONFIG_BOOT_FIH_PROFILE_HIGH": NOT_SET})


class QualificationForbiddenTest(QualificationCase, BenchForbiddenTest):
    """Every item that the bench profile forbids fails the qualification profile too."""


class QualificationKeyTest(QualificationCase, KeyTest):
    """The key rules of the bench profile hold for the qualification profile too."""


class QualificationTest(QualificationCase):
    """The pass, and the rules that the bench profile does not have."""

    def test_the_qualification_fixture_build_passes(self):
        code, out, err = self.run_main(self.arguments())
        self.assertEqual(0, code, err)
        self.assertIn("qualification", out)
        self.assertIn("not booted", out)

    def test_a_hardening_level_other_than_medium_fails(self):
        medium = "CONFIG_BOOT_FIH_PROFILE_MEDIUM"
        for level in ("CONFIG_BOOT_FIH_PROFILE_OFF", "CONFIG_BOOT_FIH_PROFILE_LOW", "CONFIG_BOOT_FIH_PROFILE_HIGH"):
            with self.subTest(level=level):
                self.assertVerdict(1, self.arguments(mcuboot={medium: NOT_SET, level: "y"}), medium)
        with self.subTest(level="none named"):
            self.assertVerdict(1, self.arguments(mcuboot={medium: None}), medium)

    def test_the_bench_profile_does_not_judge_the_hardening_level(self):
        for level in ("OFF", "MEDIUM"):
            with self.subTest(level=level):
                self.assertVerdict(0, self.arguments(profile="bench", mcuboot={
                    "CONFIG_BOOT_FIH_PROFILE_MEDIUM": NOT_SET, f"CONFIG_BOOT_FIH_PROFILE_{level}": "y"}))

    def test_one_trusted_key_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active}"'}),
                           "CONFIG_BOOT_SIGNATURE_KEY_FILE", "standby")

    def test_every_rule_of_the_bench_profile_is_in_the_qualification_profile(self):
        bench, qualification = (json.loads((PROFILES / f"{name}.json").read_text(encoding="utf-8"))
                                for name in ("bench", "qualification"))
        self.assertLessEqual(set(bench["checks"]), set(qualification.get("checks", [])))
        self.assertEqual(bench["keys"], qualification.get("keys"))
        for image in ("mcuboot", "application"):
            for kind, options in bench[image].items():
                with self.subTest(image=image, kind=kind):
                    self.assertLessEqual(set(options), set(qualification.get(image, {}).get(kind, {})))


def profile_rules(name):
    return json.loads((PROFILES / f"{name}.json").read_text(encoding="utf-8"))


# The last three write an image to a slot without the update agent's checks.
NOT_IN_A_SHIPPED_APPLICATION = ("CONFIG_CRUX_DEVELOPMENT_IMAGE", "CONFIG_CRUX_UPDATE_AGENT_SERVICE",
                                "CONFIG_CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING", "CONFIG_MCUMGR_GRP_IMG",
                                "CONFIG_USBD_DFU", "CONFIG_USB_DFU_CLASS")
HARDENING = "CONFIG_BOOT_FIH_PROFILE_MEDIUM"


class ShippingCase(ProfileCase):
    """The bench fixture build judged by the shipping profile."""

    profile = "shipping"


class ShippingForbiddenTest(ShippingCase, BenchForbiddenTest):
    """Every item that the bench profile forbids fails the shipping profile too: serial recovery, a shell, no
    signature check, the agent's counter check off."""


class ShippingRules:
    """The rules that both shipping profiles have and the bench profile does not."""

    def test_the_fixture_build_passes(self):
        code, out, err = self.run_main(self.arguments())
        self.assertEqual(0, code, err)
        self.assertIn(f"Boot profile {self.profile}: passed", out)

    def test_one_trusted_key_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active}"'}),
                           "CONFIG_BOOT_SIGNATURE_KEY_FILE", "standby")

    def test_an_application_configuration_without_the_crux_module_fails(self):
        """A resolved .config has the option, and most source files do not. A source file that sets it is not found."""
        for value in (None, NOT_SET):
            with self.subTest(value=value):
                self.assertVerdict(1, self.arguments(app={"CONFIG_CRUX_MODULE": value}), "CONFIG_CRUX_MODULE",
                                   "app.config")

    def test_an_application_option_that_must_not_ship_fails(self):
        for option in NOT_IN_A_SHIPPED_APPLICATION:
            with self.subTest(option=option):
                self.assertVerdict(1, self.arguments(app={option: "y"}), option, "app.config")

    def test_the_hardening_level_is_not_judged_yet(self):
        """Medium becomes a rule after the start time is measured. Then this test changes with the profile."""
        for level in ("OFF", "LOW", "MEDIUM", "HIGH"):
            with self.subTest(level=level):
                self.assertVerdict(0, self.arguments(mcuboot={f"CONFIG_BOOT_FIH_PROFILE_{level}": "y"}))


class ShippingTest(ShippingCase, ShippingRules):
    def test_it_differs_from_qualification_only_in_the_hardening_level_and_the_application(self):
        qualification, shipping = profile_rules("qualification"), profile_rules("shipping")
        self.assertEqual(sorted(qualification["checks"]), sorted(shipping.get("checks", [])))
        self.assertEqual(qualification["keys"], shipping.get("keys"))
        self.assertEqual(set(qualification["mcuboot"]["forbidden"]), set(shipping["mcuboot"]["forbidden"]))
        self.assertEqual(set(qualification["mcuboot"]["required"]) - {HARDENING},
                         set(shipping["mcuboot"]["required"]))
        self.assertEqual(set(qualification["application"]["forbidden"]) | set(NOT_IN_A_SHIPPED_APPLICATION),
                         set(shipping["application"]["forbidden"]))
        self.assertEqual({"CONFIG_CRUX_MODULE"}, set(shipping["application"].get("required", {})))


class ShippingKeyTest(ShippingCase, KeyTest):
    """Development keys and published test keys fail the shipping profile."""


class ShippingRecoveryCase(ProfileCase):
    """A build with safe serial recovery whose MCUboot checks the security counter, judged by the rules of the
    profile: by a copy of the profiles in which this one is marked defined."""

    profile = "shipping-with-serial-recovery"
    COUNTER = ("CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION", "CONFIG_CRUX_BOOT_COUNTER_FROM_AGENT_STORE")
    STORE = "CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH"

    def setUp(self):
        super().setUp()
        self.mcuboot_options.update({option: "y" for option in SerialRecoveryProfileTest.REQUIRED + self.COUNTER})
        self.app_options[self.STORE] = "y"
        self.defined_copy = self.tmp / "profiles"
        shutil.copytree(PROFILES, self.defined_copy)
        (self.defined_copy / f"{self.profile}.json").write_text(
            json.dumps({**profile_rules(self.profile), "status": "defined"}), encoding="utf-8")

    def arguments(self, *args, extra=(), **kwargs):
        return super().arguments(*args, extra=["--profile-dir", str(self.defined_copy), *extra], **kwargs)


class ShippingRecoveryRefusedTest(ShippingRecoveryCase):
    def test_the_profile_in_the_repository_is_refused(self):
        """It stays refused until west.yml pins a zcbor with a nesting limit (GHSA-jchr-4hhc-j9gj). Then a reviewed
        change sets the status to "defined", and this test changes with it."""
        self.assertVerdict(0, self.arguments())
        self.assertVerdict(2, ProfileCase.arguments(self), self.profile, "not yet defined")


class ShippingRecoveryTest(ShippingRecoveryCase, ShippingRules):
    def test_recovery_without_mcuboots_counter_check_fails(self):
        for option in self.COUNTER:
            for value in (None, NOT_SET, "n"):
                with self.subTest(option=option, value=value):
                    self.assertVerdict(1, self.arguments(mcuboot={option: value}), option)

    def test_another_counter_store_in_the_application_fails(self):
        """MCUboot reads the flash-area store only. With another one it finds no minimum and refuses no image."""
        for value in (None, NOT_SET):
            with self.subTest(value=value):
                self.assertVerdict(1, self.arguments(app={self.STORE: value}), self.STORE, "app.config")

    def test_the_shipping_profile_refuses_this_build(self):
        self.assertVerdict(1, self.arguments(profile="shipping"), "CONFIG_MCUBOOT_SERIAL")

    def test_a_shell_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_SHELL": "y"}), "CONFIG_SHELL", "mcuboot.config")
        self.assertVerdict(1, self.arguments(app={"CONFIG_SHELL": "y"}), "CONFIG_SHELL", "app.config")

    def test_the_agents_counter_check_off_fails(self):
        self.assertVerdict(1, self.arguments(app={"CONFIG_CRUX_UPDATE_AGENT_COUNTER": NOT_SET}),
                           "CONFIG_CRUX_UPDATE_AGENT_COUNTER")

    def test_no_signature_check_fails(self):
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256": NOT_SET,
                                                      "CONFIG_BOOT_SIGNATURE_TYPE_NONE": "y"}),
                           "CONFIG_BOOT_SIGNATURE_TYPE_NONE")
        self.assertVerdict(1, self.arguments(mcuboot={"CONFIG_BOOT_VALIDATE_SLOT0": NOT_SET}),
                           "CONFIG_BOOT_VALIDATE_SLOT0")

    def test_each_missing_recovery_setting_fails(self):
        for option in SerialRecoveryProfileTest.REQUIRED:
            with self.subTest(option=option):
                self.assertVerdict(1, self.arguments(mcuboot={option: NOT_SET}), option)

    def test_each_unsafe_recovery_setting_fails(self):
        for option in CHECK.SETTINGS.RECOVERY_FORBIDDEN:
            with self.subTest(option=option):
                self.assertVerdict(1, self.arguments(mcuboot={option: "y"}), option)

    def test_it_has_the_rules_of_recovery_and_of_shipping_and_mcuboots_counter_check(self):
        recovery, shipping = profile_rules("with-serial-recovery"), profile_rules("shipping")
        both = profile_rules(self.profile)
        self.assertEqual(set(recovery["checks"]) | {"trusted-keys"}, set(both["checks"]))
        self.assertEqual({"serial-recovery"}, set(shipping["checks"]) - set(both["checks"]))
        self.assertEqual(set(recovery["mcuboot"]["forbidden"]), set(both["mcuboot"]["forbidden"]))
        self.assertEqual(set(recovery["mcuboot"]["required"]) | set(self.COUNTER), set(both["mcuboot"]["required"]))
        self.assertEqual(shipping["keys"], both["keys"])
        self.assertEqual(shipping["application"]["forbidden"], both["application"]["forbidden"])
        self.assertEqual(set(shipping["application"].get("required", {})) | {self.STORE},
                         set(both["application"].get("required", {})))


class ShippingRecoveryKeyTest(ShippingRecoveryCase, KeyTest):
    """Development keys and published test keys fail the shipping profile with serial recovery."""


class ProfileSelectionTest(ProfileCase):
    def test_a_missing_profile_is_refused_with_the_known_names(self):
        err = self.assertVerdict(2, self.arguments(profile=None), "bench", "qualification", "shipping")
        self.assertIn("--profile", err)

    def test_an_unknown_profile_is_refused_with_the_known_names(self):
        self.assertVerdict(2, self.arguments(profile="lab"), "lab", "bench", "qualification", "shipping")

    def test_an_undefined_profile_is_refused(self):
        extra = self.custom_profile({"name": "later", "status": "not-yet-defined"})
        self.assertVerdict(2, self.arguments(profile="later", extra=extra), "not yet defined")

    def test_the_profiles_in_the_repository(self):
        names = {path.stem for path in PROFILES.glob("*.json")}
        self.assertEqual({"bench", "qualification", "shipping", "shipping-with-serial-recovery",
                          "with-serial-recovery"}, names)
        for name in sorted(names):
            with self.subTest(profile=name):
                expected = "not-yet-defined" if name == "shipping-with-serial-recovery" else "defined"
                self.assertEqual(expected, profile_rules(name)["status"])

    def test_both_pages_that_list_the_profiles_name_each_one(self):
        for page, start in (("docs/boot-overview.md", "## Boot profiles"),
                            ("tests/suites.md", "### Boot profile check")):
            section = (REPO / page).read_text(encoding="utf-8").split(f"\n{start}\n")[1].split("\n## ")[0]
            for path in PROFILES.glob("*.json"):
                with self.subTest(page=page, profile=path.stem):
                    self.assertIn(f"`{path.stem}`", section)

    def custom_profile(self, profile):
        directory = self.tmp / "profiles"
        directory.mkdir(exist_ok=True)
        (directory / f"{profile['name']}.json").write_text(json.dumps(profile), encoding="utf-8")
        return ["--profile-dir", str(directory)]

    def test_a_setting_is_judged_by_the_named_profiles_list(self):
        # Hardware downgrade prevention fails bench, and passes a profile that requires it.
        mcuboot = {"CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION": "y"}
        self.assertVerdict(1, self.arguments(mcuboot=mcuboot), "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION")
        extra = self.custom_profile({"name": "fixture", "status": "defined",
                                     "mcuboot": {"required": {"CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION": "fixture"}}})
        self.assertVerdict(0, self.arguments(profile="fixture", mcuboot=mcuboot, extra=extra))
        self.assertVerdict(1, self.arguments(profile="fixture", extra=extra), "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION")

    def test_the_trusted_keys_rule_can_be_named_by_a_profile(self):
        extra = self.custom_profile({"name": "two-keys", "status": "defined", "checks": ["trusted-keys"]})
        self.assertVerdict(0, self.arguments(profile="two-keys", extra=extra))
        self.assertVerdict(1, self.arguments(profile="two-keys", extra=extra, mcuboot={
            "CONFIG_BOOT_SIGNATURE_KEY_FILE": f'"{self.active}"'}), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_a_profile_with_an_unknown_field_is_refused(self):
        for profile in ({"name": "typo", "status": "defined", "mcuboot": {"forbiden": {}}},
                        {"name": "typo", "status": "defined", "key": {}},
                        {"name": "typo", "status": "defined", "checks": ["no-such-check"]},
                        {"name": "typo", "status": "unknown"}):
            with self.subTest(profile=profile):
                self.assertVerdict(2, self.arguments(profile="typo", extra=self.custom_profile(profile)))


class InputTest(ProfileCase):
    def test_an_elf_without_the_elf_magic_is_refused(self):
        self.assertVerdict(2, self.arguments(elf=b"MZ" + bytes(100)), "ELF")

    def test_a_truncated_or_malformed_elf_is_refused(self):
        good = elf_bytes(spki(POINT_A), spki(POINT_B))

        def patched(*fields):
            """good with each (offset, bytes) of the ELF32 header written over it."""
            data = bytearray(good)
            for offset, value in fields:
                data[offset:offset + len(value)] = value
            return bytes(data)

        # ELF32 offsets: e_phoff 28, e_ehsize 40, e_phentsize 42, e_phnum 44.
        for reason, data in (("truncated identification", b"\x7fELF"),
                             ("truncated header", good[:40]),
                             ("unknown class", patched((4, b"\x03"))),
                             ("unknown byte order", patched((5, b"\x00"))),
                             ("unknown version", patched((6, b"\x00"))),
                             ("header size 0", patched((40, struct.pack("<H", 0)))),
                             ("section header table lies outside", good[:-1]),
                             ("program header table lies outside", patched((28, struct.pack("<I", len(good))),
                                                                           (42, struct.pack("<HH", 32, 1)))),
                             ("no program or section header table", elf_file(bytes(200), sections=0))):
            with self.subTest(elf=reason):
                self.assertVerdict(2, self.arguments(elf=data), "ELF", reason)

    def test_an_elf64_big_endian_file_is_read(self):
        self.assertVerdict(0, self.arguments(elf=elf_file(bytes(100), elf_class=2, order=">", programs=1)))
        elf = elf_file(spki(POINT_DEV), elf_class=2, order=">", programs=1, sections=2)
        self.assertVerdict(1, self.arguments(elf=elf), "development", "zephyr.elf")

    def test_a_missing_elf_is_refused(self):
        argv = self.arguments()
        index = argv.index("--mcuboot-elf")
        self.assertVerdict(2, argv[:index] + argv[index + 2:], "--mcuboot-elf")

    def test_an_unreadable_input_is_refused(self):
        for option in ("--mcuboot-config", "--app-config", "--mcuboot-elf", "--development-key-digests"):
            with self.subTest(option=option):
                argv = self.arguments()
                argv[argv.index(option) + 1] = str(self.tmp / "missing")
                self.assertVerdict(2, argv)

    def test_a_missing_image_is_refused(self):
        argv = self.arguments() + ["--mcuboot-image", str(self.tmp / "missing.bin")]
        self.assertVerdict(2, argv)

    def test_development_keys_without_their_digests_are_refused(self):
        self.assertVerdict(2, self.arguments(dev=False), "--development-key-digests")

    def test_a_bad_digest_file_is_refused(self):
        for text in ("not-a-digest\n", "# only a comment\n", ""):
            with self.subTest(text=text):
                self.dev_digests = self.write("bad-digests.txt", text)
                self.assertVerdict(2, self.arguments())


class CommandLineTest(ProfileCase):
    def run_script(self, script, argv, *python_options):
        return subprocess.run([sys.executable, "-I", *python_options, str(script), *argv],
                              capture_output=True, text=True)

    def test_the_exit_codes_from_the_command_line(self):
        self.assertEqual(0, self.run_script(SCRIPT, self.arguments()).returncode)
        self.assertEqual(1, self.run_script(SCRIPT, self.arguments(app={"CONFIG_SHELL": "y"})).returncode)
        self.assertEqual(2, self.run_script(SCRIPT, self.arguments(profile="lab")).returncode)

    def test_a_missing_tool_is_not_a_verdict(self):
        tree = self.tmp / "tree" / "scripts"
        tree.mkdir(parents=True)
        shutil.copy(SCRIPT, tree / SCRIPT.name)
        shutil.copy(REPO / "scripts/check-secure-boot-settings.py", tree)
        shutil.copytree(PROFILES, self.tmp / "tree/zephyr/boot/profiles")
        result = self.run_script(tree / SCRIPT.name, self.arguments())
        self.assertEqual(2, result.returncode, result.stdout)
        self.assertNotIn("Traceback", result.stderr)
        self.assertIn("make_emmc_boot_image.py", result.stderr)

    def test_the_script_writes_nothing(self):
        argv = self.arguments()
        cache = self.tmp / "pycache"
        before = sorted(str(path) for path in self.tmp.rglob("*"))
        result = self.run_script(SCRIPT, argv, "-X", f"pycache_prefix={cache}")
        self.assertEqual(0, result.returncode, result.stderr)
        after = [str(path) for path in self.tmp.rglob("*") if cache not in path.parents and path != cache]
        self.assertEqual(before, sorted(after))
        # The prefix mirrors absolute paths, and Python's own modules land there too: only this checkout's count.
        mirror = cache / str(REPO).lstrip("/")
        self.assertEqual([], [str(path) for path in mirror.rglob("*.pyc")])
        self.assertTrue(any(cache.rglob("*.pyc")), "the cache prefix took no bytecode, so the test shows nothing")


if __name__ == "__main__":
    unittest.main()
