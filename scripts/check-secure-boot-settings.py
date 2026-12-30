#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Refuse a product build whose resolved configuration has unsafe secure-boot settings.

It reads the resolved `.config` of the two images of a sysbuild product build, MCUboot
(`<build>/mcuboot/zephyr/.config`) and the application (`<build>/<application>/zephyr/.config`), and fails when

1. the application is built without the update agent's security counter check: CONFIG_CRUX_UPDATE_AGENT_COUNTER
   is not y (docs/update-agent-contract.md, gate G8);
2. MCUboot does not validate signatures: CONFIG_BOOT_SIGNATURE_TYPE_NONE=y, or CONFIG_BOOT_VALIDATE_SLOT0 is not
   y. The second option matters in the swap and overwrite modes; RAM load and direct XIP validate the image they
   boot whatever it says, and the rule keeps it on so that a change of mode cannot drop the check;
3. MCUboot serial recovery is on: CONFIG_MCUBOOT_SERIAL=y. With --allow-serial-recovery it may be on, and the
   check fails when one of its settings is unsafe (see below);
4. MCUboot trusts or holds a published MCUboot test key: the check of zephyr/boot/make_emmc_boot_image.py, which
   also refuses a key path that is relative or cannot be read;
5. MCUboot trusts fewer than two different keys, the active and the standby key. The keys of
   CONFIG_BOOT_SIGNATURE_KEY_FILE are compared by their public key, the ECDSA P-256 point, so a key pair and its
   own public key count once. An entry from which no single P-256 point can be read is refused. The key list is
   also refused with CONFIG_BOOT_HW_KEY, CONFIG_BOOT_BUILTIN_KEY or CONFIG_BOOT_BYPASS_KEY_MATCH, which MCUboot
   says it does not work with.

--allow-serial-recovery is for development builds only until Crux pins a zcbor module with a nesting limit
(GHSA-jchr-4hhc-j9gj), and then for development and qualification builds. A session then opens on a UART only, when no
image starts or when the application requests it (CONFIG_BOOT_SERIAL_NO_APPLICATION, CONFIG_BOOT_SERIAL_BOOT_MODE),
and, if the boot mode can be stored, it ends after at most 15 minutes without a command (CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE,
CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT). An uploaded image can be marked (CONFIG_BOOT_SERIAL_IMG_GRP_IMAGE_STATE).
Every other way in, USB DFU, an upload to a chosen slot and the extra commands are refused, and a bootloader on the
flash-disk driver may erase in a session only. A pass does not clear a unit for shipping: recovery is off there by
default. To switch it on, a product needs MCUboot 2.5.2 or later with its security counter check on
(CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION), a zcbor module with a nesting limit and a written risk assessment that
accepts the open port. The check names the counter check when it is off. It cannot see the version of MCUboot, the
zcbor module or the risk assessment.

Sysbuild sets MCUboot's CONFIG_BOOT_SIGNATURE_KEY_FILE from SB_CONFIG_BOOT_SIGNATURE_KEY_FILE, so the MCUboot
.config names the keys that the bootloader embeds. The option names and their sources are listed in
tests/build/test_check_secure_boot_settings.py.

Limits: rule 5 reads ECDSA P-256 keys only, the signature type of Crux's boot composition. It refuses every
Ed25519 and RSA key list, because an Ed25519 private key file (PKCS #8 version 1) holds no public key, and the
check derives none. The check reads files only: it builds, signs, programs and boots nothing, and shows how the
images were configured, not how the bootloader behaves on a board. No CI job runs it on a build yet; a product
runs it on its release build.

Usage: scripts/check-secure-boot-settings.py --mcuboot-config FILE --app-config FILE [--allow-serial-recovery]
Exit status: 0 every rule passed, 1 a rule failed, 2 the check cannot run (a file missing, unreadable or without a
single CONFIG_ option, or zephyr/boot/make_emmc_boot_image.py missing).
"""
import argparse
import base64
import binascii
import importlib.util
import os
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
EMMC_TOOL_PATH = REPOSITORY / "zephyr/boot/make_emmc_boot_image.py"


def _load_emmc_tool():
    """The eMMC image tool as a module, or None if it is missing. It is loaded without writing its bytecode
    beside it: a read-only check must leave the Crux checkout of a product unchanged."""
    if not EMMC_TOOL_PATH.is_file():
        return None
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

COUNTER = "CONFIG_CRUX_UPDATE_AGENT_COUNTER"
SIGNATURE_NONE = "CONFIG_BOOT_SIGNATURE_TYPE_NONE"
VALIDATE_PRIMARY = "CONFIG_BOOT_VALIDATE_SLOT0"
SERIAL_RECOVERY = "CONFIG_MCUBOOT_SERIAL"
# MCUboot boot/zephyr/Kconfig.serial_recovery, and the options of zephyr/boot/hooks and zephyr/drivers/flash here.
RECOVERY_REQUIRED = {
    "CONFIG_BOOT_SERIAL_UART": "a UART is the only transport that this check allows",
    "CONFIG_BOOT_SERIAL_BOOT_MODE": "without it no session has a time limit",
    "CONFIG_BOOT_SERIAL_NO_APPLICATION": "without it MCUboot can stop with no way to repair the unit",
    "CONFIG_BOOT_SERIAL_IMG_GRP_IMAGE_STATE": "without it nobody can mark an uploaded image, and MCUboot with revert "
                                              "erases an image without a mark",
    "CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE": "without it a session can check the image in the RAM and not the one "
                                              "in the slot, and a unit without an image waits without a limit",
}
RECOVERY_FORBIDDEN = {
    "CONFIG_BOOT_SERIAL_CDC_ACM": "it opens serial recovery over USB",
    "CONFIG_BOOT_SERIAL_ENTRANCE_GPIO": "a pin opens a session without a limit",
    "CONFIG_BOOT_SERIAL_PIN_RESET": "every pin reset opens a session without a limit",
    "CONFIG_BOOT_SERIAL_WAIT_FOR_DFU": "MCUboot accepts commands at every start",
    "CONFIG_MCUBOOT_SERIAL_DIRECT_IMAGE_UPLOAD": "the sender chooses the slot that an upload replaces",
    "CONFIG_BOOT_MGMT_ECHO": "it adds a command that recovery does not need",
    "CONFIG_ENABLE_MGMT_PERUSER": "it adds commands that recovery does not need",
    "CONFIG_BOOT_MGMT_MCUMGR_PARAMS": "it adds a command that recovery does not need",
    "CONFIG_BOOT_SERIAL_IMG_GRP_SLOT_INFO": "it adds a command that recovery does not need",
    **dict.fromkeys(("CONFIG_BOOT_USB_DFU", "CONFIG_BOOT_USB_DFU_WAIT", "CONFIG_BOOT_USB_DFU_GPIO",
                     "CONFIG_BOOT_USB_DFU_NO_APPLICATION", "CONFIG_BOOT_USB_DFU_PERMANENT_DOWNLOAD"),
                    "it is a second way to write an image, over USB (MCUboot boot/zephyr/Kconfig)"),
}
RECOVERY_LIMIT = "CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT"
# A choice of this project, as MCUboot sets no upper bound: the port has no login, so it stays open no longer than an
# idle session of the management services does in the reference policy, 15 minutes (docs/management-in-a-product.md).
RECOVERY_LIMIT_MAX_MS = 15 * 60 * 1000
FLASH_DISK = "CONFIG_CRUX_FLASH_DISK"
FLASH_DISK_REQUIRED = ("CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE", "CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY")
MCUBOOT_COUNTER = "CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION"
KEY_FILE = "CONFIG_BOOT_SIGNATURE_KEY_FILE"
# MCUboot boot/zephyr/Kconfig, help of BOOT_SIGNATURE_KEY_FILE: "Multi-key mode is mutually exclusive with
# BOOT_HW_KEY, BOOT_BUILTIN_KEY, and BOOT_BYPASS_KEY_MATCH."
KEY_LIST_EXCLUSIONS = ("CONFIG_BOOT_HW_KEY", "CONFIG_BOOT_BUILTIN_KEY", "CONFIG_BOOT_BYPASS_KEY_MATCH")

# DER of the key files (RFC 5480 SubjectPublicKeyInfo, RFC 5915 ECPrivateKey, RFC 5208 PKCS #8).
SEQUENCE, INTEGER, BIT_STRING, OCTET_STRING, OBJECT_ID = 0x30, 0x02, 0x03, 0x04, 0x06
SEC1_PARAMETERS, SEC1_PUBLIC_KEY = 0xA0, 0xA1
EC_PUBLIC_KEY = bytes.fromhex("2a8648ce3d0201")  # 1.2.840.10045.2.1
PRIME256V1 = bytes.fromhex("2a8648ce3d030107")  # 1.2.840.10045.3.1.7
POINT_SIZE = 65  # 0x04, then X and Y of 32 bytes each: the uncompressed form


def parse_config(text):
    return EMMC_TOOL.parse_config(text)


def validation_problems(config):
    problems = []
    if config.get(SIGNATURE_NONE, "n") != "n":
        problems.append(f"{SIGNATURE_NONE}=y: MCUboot checks only a hash, so any image boots. "
                        "Choose a signature type (SB_CONFIG_BOOT_SIGNATURE_TYPE_*)")
    if config.get(VALIDATE_PRIMARY) != "y":
        problems.append(f"{VALIDATE_PRIMARY} is not y: in the swap and overwrite modes MCUboot would boot the "
                        "primary slot without checking its signature (RAM load and direct XIP check it anyway). "
                        "Leave it at its default, y, so that a change of mode cannot drop the check")
    return problems


def serial_recovery_problems(config, allowed=False):
    if config.get(SERIAL_RECOVERY, "n") != "n":
        if allowed:
            return recovery_setting_problems(config)
        return [f"{SERIAL_RECOVERY}=y: MCUboot serial recovery accepts images and commands over a serial port. "
                "Build the product's MCUboot without it"]
    return []


def recovery_setting_problems(config):
    """What is unsafe in the settings of a bootloader that may have serial recovery."""
    problems = [f"{option} is not y: {reason}" for option, reason in RECOVERY_REQUIRED.items()
                if config.get(option) != "y"]
    problems += [f"{option}=y: {reason}" for option, reason in RECOVERY_FORBIDDEN.items()
                 if config.get(option, "n") != "n"]
    limit = config.get(RECOVERY_LIMIT, "")
    if not limit.isdecimal() or int(limit) == 0:
        problems.append(f"{RECOVERY_LIMIT} is not above 0: a session would wait for commands without a limit")
    elif int(limit) > RECOVERY_LIMIT_MAX_MS:
        problems.append(f"{RECOVERY_LIMIT} is above {RECOVERY_LIMIT_MAX_MS}: a port without a login would stay open "
                        "for more than 15 minutes without a command")
    if config.get(FLASH_DISK) == "y":
        problems += [f"{option} is not y: the bootloader may erase a slot in a recovery session only"
                     for option in FLASH_DISK_REQUIRED if config.get(option) != "y"]
    return problems


def _element(data):
    """(tag, content, rest) of the first DER element of data."""
    if len(data) < 2:
        raise ValueError("truncated element")
    tag, length, offset = data[0], data[1], 2
    if length & 0x80:
        count = length & 0x7F
        if not 1 <= count <= 4 or len(data) < 2 + count:
            raise ValueError("bad length")
        length, offset = int.from_bytes(data[2:2 + count], "big"), 2 + count
    if offset + length > len(data):
        raise ValueError("element runs past its container")
    return tag, data[offset:offset + length], data[offset + length:]


def _elements(data):
    items = []
    while data:
        tag, content, data = _element(data)
        items.append((tag, content))
    return items


def _sequence(der):
    tag, content, rest = _element(der)
    if tag != SEQUENCE or rest:
        raise ValueError("not one SEQUENCE")
    return _elements(content)


def _point(bit_string):
    if len(bit_string) != 1 + POINT_SIZE or bit_string[0] != 0 or bit_string[1] != 0x04:
        raise ValueError("not an uncompressed P-256 point")
    return bit_string[1:]


def _check_p256_algorithm(content):
    if _elements(content) != [(OBJECT_ID, EC_PUBLIC_KEY), (OBJECT_ID, PRIME256V1)]:
        raise ValueError("not an EC key on P-256")


def _spki_point(der):
    items = _sequence(der)
    if [tag for tag, _ in items] != [SEQUENCE, BIT_STRING]:
        raise ValueError("not a SubjectPublicKeyInfo")
    _check_p256_algorithm(items[0][1])
    return _point(items[1][1])


def _sec1_point(der, curve_known=False):
    items = _sequence(der)
    if len(items) < 2 or items[0] != (INTEGER, b"\x01") or items[1][0] != OCTET_STRING:
        raise ValueError("not an ECPrivateKey")
    point = None
    for tag, content in items[2:]:
        inner = _elements(content)
        if tag == SEC1_PARAMETERS:
            if inner != [(OBJECT_ID, PRIME256V1)]:
                raise ValueError("not on P-256")
            curve_known = True
        elif tag == SEC1_PUBLIC_KEY:
            if len(inner) != 1 or inner[0][0] != BIT_STRING:
                raise ValueError("bad public key field")
            point = _point(inner[0][1])
    if point is None:
        raise ValueError("no public key in the private key")
    if not curve_known:
        raise ValueError("no curve named")
    return point


def _pkcs8_point(der):
    items = _sequence(der)
    if (len(items) < 3 or items[0][0] != INTEGER or items[0][1] not in (b"\x00", b"\x01")
            or items[1][0] != SEQUENCE or items[2][0] != OCTET_STRING):
        raise ValueError("not a PKCS #8 private key")
    _check_p256_algorithm(items[1][1])
    return _sec1_point(items[2][1], curve_known=True)


KEY_READERS = {"PUBLIC KEY": _spki_point, "EC PRIVATE KEY": _sec1_point, "PRIVATE KEY": _pkcs8_point}


def _pem_blocks(text):
    """(label, DER) of each PEM block in text."""
    blocks, label, body = [], None, []
    for line in text.splitlines():
        line = line.strip()
        if line.startswith("-----BEGIN ") and line.endswith("-----"):
            label, body = line[len("-----BEGIN "):-len("-----")], []
        elif line.startswith("-----END ") and label is not None:
            try:
                blocks.append((label, base64.b64decode("".join(body), validate=True)))
            except binascii.Error:
                blocks.append((label, b""))
            label = None
        elif label is not None and ":" not in line:
            body.append(line)
    return blocks


def public_key(path):
    """The P-256 public point of the one key in a key file, or None with why it cannot be read."""
    try:
        text = Path(path).read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        return None, f"cannot be read ({error})"
    points = set()
    for label, der in _pem_blocks(text):
        reader = KEY_READERS.get(label)
        if reader is None:
            continue  # not a key, such as the EC PARAMETERS block that `openssl ecparam -genkey` writes first
        try:
            points.add(reader(der))
        except ValueError as error:
            return None, f"holds a {label} block that gives no ECDSA P-256 public key ({error})"
    if len(points) != 1:
        return None, "holds no ECDSA P-256 key" if not points else "holds more than one key"
    return points.pop(), None


def trusted_key_problems(config):
    problems = [f"{option}=y: MCUboot's key list ({KEY_FILE}) does not work with it. Turn it off and embed the "
                "active and the standby key through the list"
                for option in KEY_LIST_EXCLUSIONS if config.get(option, "n") != "n"]
    entries = [entry.strip() for entry in config.get(KEY_FILE, "").split(",") if entry.strip()]
    distinct = set()
    for entry in entries:
        if not os.path.isabs(entry):
            continue  # the test-key check refuses a relative path; this check cannot know where MCUboot found it
        point, reason = public_key(entry)
        if point is None:
            problems.append(f"{KEY_FILE}: {entry} {reason}. The check compares the public keys and reads "
                            "ECDSA P-256 keys only")
        else:
            distinct.add(point)
    if len(distinct) < 2:
        problems.append(f"{KEY_FILE} names {len(distinct)} different public key(s), and a product needs two: the "
                        "active key first, then the standby public key (docs/update-agent-contract.md, Trusted keys)")
    return problems


def bootloader_problems(config, allow_serial_recovery=False):
    return (validation_problems(config) + serial_recovery_problems(config, allow_serial_recovery)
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
    parser.add_argument("--allow-serial-recovery", action="store_true",
                        help="accept MCUboot serial recovery with safe settings, for a build that does not ship")
    arguments = parser.parse_args(argv)
    if EMMC_TOOL is None:
        print(f"secure-boot settings check: {EMMC_TOOL_PATH} is missing; run the check from a complete Crux "
              "checkout.", file=sys.stderr)
        return 2

    def check_bootloader(config):
        return bootloader_problems(config, arguments.allow_serial_recovery)

    failures, configs = [], []
    for path, check in ((arguments.mcuboot_config, check_bootloader),
                        (arguments.app_config, application_problems)):
        config, problem = read_config(path)
        if problem:
            print(f"secure-boot settings check: {problem}", file=sys.stderr)
            return 2
        configs.append(config)
        failures.extend(f"{path}: {error}" for error in check(config))
    if failures:
        for failure in failures:
            print(f"secure-boot settings check failed: {failure}", file=sys.stderr)
        return 1
    print("Secure-boot settings: passed (configuration read only, not booted).")
    if configs[0].get(SERIAL_RECOVERY) == "y":
        print("Allowed with serial recovery on: not cleared for shipping."
              + ("" if configs[0].get(MCUBOOT_COUNTER) == "y" else f" {MCUBOOT_COUNTER} is off."))
    return 0


if __name__ == "__main__":
    sys.exit(main())
