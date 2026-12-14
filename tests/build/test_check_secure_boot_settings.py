#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check scripts/check-secure-boot-settings.py, the secure-boot settings check of a product build.

The check reads the resolved `.config` of the MCUboot image and of the application of a sysbuild build and
fails when

* the application is built without the update agent's security counter check
  (CONFIG_CRUX_UPDATE_AGENT_COUNTER, gate G8 of docs/update-agent-contract.md),
* MCUboot does not validate signatures (CONFIG_BOOT_SIGNATURE_TYPE_NONE=y, or CONFIG_BOOT_VALIDATE_SLOT0 off),
* MCUboot serial recovery is on (CONFIG_MCUBOOT_SERIAL=y),
* MCUboot trusts or holds a published MCUboot test key (the eMMC image tool's check, reused), or
* CONFIG_BOOT_SIGNATURE_KEY_FILE names fewer than two different keys (active and standby), or the bootloader
  takes its key from somewhere else (CONFIG_BOOT_HW_KEY or CONFIG_BOOT_BUILTIN_KEY).

Where the option names come from (read in the pinned sources for this change, MCUboot d7a6b3d9 and Zephyr
41d10b59 of west.yml, fetched from the upstream repositories outside this repository):

* MCUboot boot/zephyr/Kconfig: BOOT_SIGNATURE_TYPE_NONE ("No signature; use only hash check"),
  BOOT_VALIDATE_SLOT0 (default y), BOOT_SIGNATURE_KEY_FILE ("PEM key file (or comma-separated list)"; multi-key
  mode is mutually exclusive with BOOT_HW_KEY and BOOT_BUILTIN_KEY), BOOT_HW_KEY and BOOT_BUILTIN_KEY.
* MCUboot boot/zephyr/Kconfig.serial_recovery: MCUBOOT_SERIAL ("MCUboot serial recovery").
* MCUboot boot/zephyr/CMakeLists.txt: each comma-separated entry of BOOT_SIGNATURE_KEY_FILE becomes one embedded
  key, and MCUBOOT_SIGN_KEY_COUNT is the number of entries; the same file twice is embedded twice.
* Zephyr share/sysbuild/images/bootloader/CMakeLists.txt: SB_CONFIG_BOOT_SIGNATURE_KEY_FILE becomes MCUboot's
  CONFIG_BOOT_SIGNATURE_KEY_FILE, so the MCUboot .config names the keys that the bootloader trusts.
* zephyr/Kconfig in this repository: CRUX_UPDATE_AGENT_COUNTER.

The keys here are stand-in PEM blocks of a few bytes, written to a temporary directory: no key is generated
or stored. The tests use the standard library only, as the repository tests run this directory without west.
"""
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

# The private-key marker is joined at run time, so tests/build/test_no_committed_secrets.py and secret
# scanners do not read this stand-in as a stored key.
PRIVATE = "PRIVATE" + " KEY-----"
ACTIVE_PEM = f"-----BEGIN {PRIVATE}\nQWN0aXZlIGtleSBzdGFuZC1pbg==\n-----END {PRIVATE}\n"
STANDBY_PEM = "-----BEGIN PUBLIC KEY-----\nU3RhbmRieSBrZXkgc3RhbmQtaW4=\n-----END PUBLIC KEY-----\n"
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
            "CONFIG_MCUBOOT_SERIAL": NOT_SET,
        }
        options.update(changes)
        return config_text(options)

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


class SerialRecoveryTest(KeysCase):
    """Rule 3: MCUboot serial recovery is off."""

    def test_serial_recovery_fails(self):
        self.assertRefused(self.bootloader_problems(self.mcuboot(CONFIG_MCUBOOT_SERIAL="y")),
                           "CONFIG_MCUBOOT_SERIAL")

    def test_serial_recovery_absent_or_off_passes(self):
        for value in (None, NOT_SET, "n"):
            with self.subTest(value=value):
                self.assertEqual([], self.bootloader_problems(self.mcuboot(CONFIG_MCUBOOT_SERIAL=value)))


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

    def test_the_same_file_without_a_pem_block_twice_fails(self):
        # Nothing to compare by content, so the check compares the resolved paths.
        odd = self.key("odd-format.key", "not a PEM file\n")
        self.assertRefused(self.keys(f'"{odd},{odd}"'), "CONFIG_BOOT_SIGNATURE_KEY_FILE")

    def test_two_different_keys_pass(self):
        self.assertEqual([], self.keys(f'"{self.active},{self.standby}"'))

    def test_three_different_keys_pass(self):
        third = self.key("third-public.pem", STANDBY_PEM.replace("U3RhbmRieSBr", "VGhpcmQga2V5"))
        self.assertEqual([], self.keys(f'"{self.active},{self.standby},{third}"'))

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

    def run_check(self, mcuboot, app):
        return subprocess.run([sys.executable, "-I", str(SCRIPT), "--mcuboot-config", str(mcuboot),
                               "--app-config", str(app)], capture_output=True, text=True)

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


if __name__ == "__main__":
    unittest.main()
