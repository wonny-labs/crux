#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-boot-profile.py, which judges a product build against a named boot profile.

The check reads the resolved `.config` of MCUboot and of the application, the MCUboot ELF and, optionally, the
eMMC boot image or signed binary made from it. The profile named by --profile lists the settings it forbids and
requires, the existing secure-boot rules it applies, and its key rules. Only `bench` is defined; `qualification`
and `shipping` are refused until they are.

The bench profile fails a build with
* MCUboot serial recovery (CONFIG_MCUBOOT_SERIAL and the options of Kconfig.serial_recovery),
* a Zephyr shell in MCUboot or in the application (CONFIG_SHELL; the Zephyr shell has no login, and the Crux
  console with its login is CONFIG_CRUX_CLI_CONSOLE),
* signature validation off (CONFIG_BOOT_SIGNATURE_TYPE_NONE=y, or CONFIG_BOOT_VALIDATE_SLOT0 not y),
* hardware downgrade prevention on (CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION),
* gate G8 off (CONFIG_CRUX_UPDATE_AGENT_COUNTER not y),
* a published MCUboot test key or a development key named in the MCUboot .config or embedded in an MCUboot
  image.

Sources read for the option names, at the pins of west.yml (MCUboot d7a6b3d9, Zephyr 41d10b59):
* MCUboot boot/zephyr/Kconfig: MCUBOOT_HW_DOWNGRADE_PREVENTION ("HW based downgrade prevention"); no symbol of
  that file names a shell.
* MCUboot boot/zephyr/Kconfig.serial_recovery: MCUBOOT_SERIAL and the BOOT_SERIAL_*, BOOT_MGMT_* and
  ENABLE_MGMT_PERUSER options.
* Zephyr subsys/shell/Kconfig: SHELL ("Shell"); it defines no login.
* MCUboot scripts/imgtool/keys/general.py and ecdsa.py: `getpub` writes get_public_bytes() as a C array, and for
  ECDSA that is the DER SubjectPublicKeyInfo.
* zephyr/Kconfig in this repository: CRUX_CLI_CONSOLE (the serial console with its login) and
  CRUX_UPDATE_AGENT_COUNTER.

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


def elf_bytes(*keys):
    """An ELF magic, filler and each embedded key as the C array of `imgtool getpub` places it."""
    data = b"\x7fELF" + bytes(60)
    for key in keys:
        data += b"\x04\x00\x11" * 7 + key + bytes(13)
    return data


class ProfileCase(unittest.TestCase):
    """A good bench build in a temporary directory: two stand-in keys, both .config files, an ELF holding the
    two public keys, and a development-key digest file that names a third key."""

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

    def arguments(self, profile="bench", mcuboot=None, app=None, elf=None, images=(), dev=True, extra=()):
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


class ProfileSelectionTest(ProfileCase):
    def test_a_missing_profile_is_refused_with_the_known_names(self):
        err = self.assertVerdict(2, self.arguments(profile=None), "bench", "qualification", "shipping")
        self.assertIn("--profile", err)

    def test_an_unknown_profile_is_refused_with_the_known_names(self):
        self.assertVerdict(2, self.arguments(profile="lab"), "lab", "bench", "qualification", "shipping")

    def test_an_undefined_profile_is_refused(self):
        for name in ("qualification", "shipping"):
            with self.subTest(profile=name):
                self.assertVerdict(2, self.arguments(profile=name), "not yet defined")

    def test_the_profiles_in_the_repository(self):
        self.assertEqual({"bench", "qualification", "shipping"}, {path.stem for path in PROFILES.glob("*.json")})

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
