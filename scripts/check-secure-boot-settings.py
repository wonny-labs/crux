#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Refuse a product build whose resolved configuration has unsafe secure-boot settings.

It reads the resolved `.config` of the two images of a sysbuild product build, MCUboot
(`<build>/mcuboot/zephyr/.config`) and the application (`<build>/<application>/zephyr/.config`), and fails when

1. the application is built without the update agent's security counter check: CONFIG_CRUX_UPDATE_AGENT_COUNTER
   is not y (docs/update-agent-contract.md, gate G8);
2. MCUboot does not validate signatures: CONFIG_BOOT_SIGNATURE_TYPE_NONE=y, or CONFIG_BOOT_VALIDATE_SLOT0 is not y;
3. MCUboot serial recovery is on: CONFIG_MCUBOOT_SERIAL=y;
4. MCUboot trusts or holds a published MCUboot test key: the check of zephyr/boot/make_emmc_boot_image.py, which
   also refuses a key path that is relative or cannot be read;
5. MCUboot trusts fewer than two different keys, the active and the standby key: CONFIG_BOOT_SIGNATURE_KEY_FILE
   names fewer than two keys that differ by content (or by resolved path, for a file without a PEM block), or
   CONFIG_BOOT_HW_KEY or CONFIG_BOOT_BUILTIN_KEY takes the key from elsewhere.

Sysbuild sets MCUboot's CONFIG_BOOT_SIGNATURE_KEY_FILE from SB_CONFIG_BOOT_SIGNATURE_KEY_FILE, so the MCUboot
.config names the keys that the bootloader embeds. The option names and their sources are listed in
tests/build/test_check_secure_boot_settings.py.

Limits: a key pair and its own public key in two files count as two keys, because the check compares file
content and does not derive public keys. The check reads files only: it builds, signs, programs and boots
nothing, and shows how the images were configured, not how the bootloader behaves on a board. No CI job runs it
on a build yet; a product runs it on its release build.

Usage: scripts/check-secure-boot-settings.py --mcuboot-config FILE --app-config FILE
Exit status: 0 every rule passed, 1 a rule failed, 2 a file cannot be used (missing, unreadable or without a
single CONFIG_ option).
"""
import argparse
import importlib.util
import os
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
EMMC_TOOL_PATH = REPOSITORY / "zephyr/boot/make_emmc_boot_image.py"


def _load_emmc_tool():
    """The eMMC image tool as a module, loaded without writing its bytecode beside it: a read-only check must
    leave the Crux checkout of a product unchanged."""
    spec = importlib.util.spec_from_file_location("make_emmc_boot_image", EMMC_TOOL_PATH)
    module = importlib.util.module_from_spec(spec)
    saved, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = saved
    return module


# The eMMC image tool holds the one list of MCUboot's published keys and their digests; this check reuses its
# reading of a .config and its test-key check rather than keeping a second copy.
EMMC_TOOL = _load_emmc_tool()
parse_config = EMMC_TOOL.parse_config

COUNTER = "CONFIG_CRUX_UPDATE_AGENT_COUNTER"
SIGNATURE_NONE = "CONFIG_BOOT_SIGNATURE_TYPE_NONE"
VALIDATE_PRIMARY = "CONFIG_BOOT_VALIDATE_SLOT0"
SERIAL_RECOVERY = "CONFIG_MCUBOOT_SERIAL"
KEY_FILE = "CONFIG_BOOT_SIGNATURE_KEY_FILE"
OTHER_KEY_SOURCES = ("CONFIG_BOOT_HW_KEY", "CONFIG_BOOT_BUILTIN_KEY")


def validation_problems(config):
    problems = []
    if config.get(SIGNATURE_NONE, "n") != "n":
        problems.append(f"{SIGNATURE_NONE}=y: MCUboot checks only a hash, so any image boots. "
                        "Choose a signature type (SB_CONFIG_BOOT_SIGNATURE_TYPE_*)")
    if config.get(VALIDATE_PRIMARY) != "y":
        problems.append(f"{VALIDATE_PRIMARY} is not y: MCUboot would boot the primary slot without checking "
                        "its signature. Leave it at its default, y")
    return problems


def serial_recovery_problems(config):
    if config.get(SERIAL_RECOVERY, "n") != "n":
        return [f"{SERIAL_RECOVERY}=y: MCUboot serial recovery accepts images and commands over a serial port. "
                "Build the product's MCUboot without it"]
    return []


def _key_identity(path):
    """The digests of the PEM blocks of a key file, or its resolved path if it cannot be read or holds none."""
    try:
        digests = frozenset(EMMC_TOOL.pem_digests(Path(path).read_text(encoding="utf-8")))
    except (OSError, UnicodeDecodeError):
        digests = frozenset()
    return digests or os.path.realpath(path)


def _same_key(first, second):
    if isinstance(first, frozenset) and isinstance(second, frozenset):
        return bool(first & second)
    return first == second


def trusted_key_problems(config):
    problems = [f"{option}=y: the bootloader does not take its keys from {KEY_FILE}, so they cannot be "
                "counted here. Embed the active and the standby key through that list"
                for option in OTHER_KEY_SOURCES if config.get(option, "n") != "n"]
    entries = [entry.strip() for entry in config.get(KEY_FILE, "").split(",") if entry.strip()]
    distinct = []
    for entry in entries:
        identity = _key_identity(entry)
        if not any(_same_key(identity, seen) for seen in distinct):
            distinct.append(identity)
    if len(distinct) < 2:
        problems.append(f"{KEY_FILE} names {len(distinct)} different key(s), and a product needs two: the active "
                        "key first, then the standby public key (docs/update-agent-contract.md, Trusted keys)")
    return problems


def bootloader_problems(config):
    return (validation_problems(config) + serial_recovery_problems(config)
            + EMMC_TOOL.test_key_problems(config) + trusted_key_problems(config))


def application_problems(config):
    if config.get(COUNTER) != "y":
        return [f"{COUNTER} is not y: the update agent would accept an image with a lower security counter. "
                "Enable it with a counter store provider (docs/update-agent-contract.md, gate G8)"]
    return []


def read_config(path):
    """The parsed options of a file, or None with a message when it cannot be used."""
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        return None, f"cannot read {path}: {getattr(error, 'strerror', None) or error}"
    config = parse_config(text)
    if not config:
        return None, f"{path} holds no CONFIG_ option, so it is not a resolved configuration"
    return config, None


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--mcuboot-config", required=True, type=Path, help="<build>/mcuboot/zephyr/.config")
    parser.add_argument("--app-config", required=True, type=Path, help="<build>/<application>/zephyr/.config")
    arguments = parser.parse_args(argv)
    failures = []
    for path, check in ((arguments.mcuboot_config, bootloader_problems),
                        (arguments.app_config, application_problems)):
        config, problem = read_config(path)
        if problem:
            print(f"secure-boot settings check: {problem}", file=sys.stderr)
            return 2
        failures.extend(f"{path}: {error}" for error in check(config))
    if failures:
        for failure in failures:
            print(f"secure-boot settings check failed: {failure}", file=sys.stderr)
        return 1
    print("Secure-boot settings: passed (configuration read only, not booted).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
