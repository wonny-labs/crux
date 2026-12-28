#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Judge a product build against a named boot profile.

A profile is a JSON file in zephyr/boot/profiles/ (or --profile-dir), named by --profile. It lists

* "mcuboot" and "application": the options that the MCUboot .config and the application .config must not set
  ("forbidden": set to anything but n) or must set to y ("required"), each with its reason;
* "checks": rules of scripts/check-secure-boot-settings.py, reused as they are: "signature-validation",
  "serial-recovery", "trusted-keys" (MCUboot) and "update-counter" (the application, gate G8);
* "keys": "published-test-keys" and "development-keys", each "forbidden".

A profile whose "status" is "not-yet-defined" is refused, so that it can never pass a build by being empty.

Key rules. A key is found in two places:

1. The key files of the MCUboot .config (CONFIG_BOOT_SIGNATURE_KEY_FILE, a comma-separated list, and
   CONFIG_BOOT_ENCRYPTION_KEY_FILE). Published MCUboot test keys: the check of zephyr/boot/make_emmc_boot_image.py,
   reused. Development keys: the SHA-256 of the DER of each PEM block, of the key's P-256 public point and of the
   point as a SubjectPublicKeyInfo is compared with the digest list. A key file that gives no one P-256 public
   point (several keys, another algorithm, a block that cannot be read) fails, because it cannot be cleared.
2. The bytes of the MCUboot ELF (the image loaded on the J-Link path) and of each --mcuboot-image (the eMMC boot
   image or signed binary made from it). MCUboot's build embeds each key as the C array that `imgtool getpub`
   writes from get_public_bytes(), which for ECDSA is the DER SubjectPublicKeyInfo (MCUboot
   scripts/imgtool/keys/general.py and ecdsa.py at d7a6b3d9). For a P-256 key that is 26 header bytes
   (30 59 30 13 06 07 2a8648ce3d0201 06 08 2a8648ce3d030107 03 42 00) and the 65-byte point starting 04. Every
   65 bytes starting 04 are taken as a point; the SHA-256 of the point and of the header and point are
   compared with the published test-key digests of the eMMC image tool and with the development digests. The
   raw point is scanned because a digest list may name a key by its point; that MCUboot embeds a raw point in
   some configuration is not verified.

Development-key digests are never stored in this repository: --development-key-digests names a file outside it,
one SHA-256 in hex per line, optionally followed by a label; blank lines and lines starting with # are skipped.
List each key by the SHA-256 of its public key, the SubjectPublicKeyInfo DER (`openssl pkey -in KEY -pubout
-outform DER`), or of its 65-byte public point: both are found in the key files and in the image bytes. A
digest of a private key's DER matches only a .config key file that holds that same private key; the image scan
sees public keys only, so it never finds a key listed that way.

The MCUboot ELF must be a whole ELF file: a known class, byte order and version, a header of its class's size,
and at least one program or section header table that lies inside the file (System V gABI, "ELF Header").

Limits: the scan finds P-256 public keys in the two layouts above only, not Ed25519 or RSA keys, and not a key
stored in another form. The bench profile therefore requires CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y; a profile
that admits another signature type gets no key evidence from the image scan. The check reads files only: it builds, signs, programs and boots nothing, and is not a
board result. No CI job runs it yet.

Usage: scripts/check-boot-profile.py --profile NAME --mcuboot-config FILE --app-config FILE --mcuboot-elf FILE
       [--mcuboot-image FILE ...] [--development-key-digests FILE] [--profile-dir DIR]
Exit status: 0 the build passes the profile, 1 a rule failed, 2 the check cannot run (no or an unknown profile,
a profile not yet defined or malformed, an input missing, unreadable or of the wrong kind, or a tool missing).
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import struct
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
SETTINGS_PATH = REPOSITORY / "scripts/check-secure-boot-settings.py"
PROFILE_DIR = REPOSITORY / "zephyr/boot/profiles"


def _load(name, path):
    """A Python file as a module, or None if it is missing. No bytecode is written beside it: a read-only check
    must leave the Crux checkout of a product unchanged."""
    if not path.is_file():
        return None
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    saved, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = saved
    return module


# The secure-boot settings check holds the rules reused here and loads the eMMC image tool, which holds the one
# list of MCUboot's published keys.
SETTINGS = _load("check_secure_boot_settings", SETTINGS_PATH)
EMMC_TOOL = SETTINGS.EMMC_TOOL if SETTINGS is not None else None

CHECKS = {
    "signature-validation": ("mcuboot", "validation_problems"),
    "serial-recovery": ("mcuboot", "serial_recovery_problems"),
    "trusted-keys": ("mcuboot", "trusted_key_problems"),
    "update-counter": ("application", "application_problems"),
}
KEY_RULES = ("published-test-keys", "development-keys")
STATUSES = ("defined", "not-yet-defined")
PROFILE_FIELDS = {"name", "status", "description", "checks", "mcuboot", "application", "keys"}
IMAGE_FIELDS = {"forbidden", "required"}

ELF_MAGIC = b"\x7fELF"
ELF_IDENT_SIZE, ELF_VERSION = 16, 1  # EI_NIDENT; EV_CURRENT
# EI_CLASS: ELFCLASS32, ELFCLASS64 -> (address format, e_ehsize, e_phentsize, e_shentsize); EI_DATA: byte order.
ELF_CLASSES = {1: ("I", 52, 32, 40), 2: ("Q", 64, 56, 64)}
ELF_BYTE_ORDERS = {1: "<", 2: ">"}  # ELFDATA2LSB, ELFDATA2MSB
# RFC 5480 SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point.
SPKI_P256_HEADER = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200")
POINT_SIZE = 65
DIGEST = re.compile(r"^[0-9a-fA-F]{64}$")


class CannotRun(Exception):
    """The check cannot give a verdict."""


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def point_digests(point):
    """The digests under which a P-256 public point is named: of the point, and of it as a
    SubjectPublicKeyInfo."""
    return {sha256(point), sha256(SPKI_P256_HEADER + point)}


def known_profiles(directory):
    return sorted(path.stem for path in Path(directory).glob("*.json"))


def _check_options(section, where):
    if not isinstance(section, dict) or set(section) - IMAGE_FIELDS:
        raise CannotRun(f"{where} must hold only {sorted(IMAGE_FIELDS)}")
    for kind, options in section.items():
        if not isinstance(options, dict) or not all(
                isinstance(name, str) and name.startswith("CONFIG_") and isinstance(reason, str)
                for name, reason in options.items()):
            raise CannotRun(f"{where}.{kind} must map CONFIG_ options to their reasons")


def load_profile(directory, name):
    """The profile called name in directory, checked for its shape."""
    names = known_profiles(directory)
    if name is None:
        raise CannotRun(f"name a profile with --profile; known profiles: {', '.join(names) or 'none'}")
    if name not in names:
        raise CannotRun(f"unknown profile {name}; known profiles: {', '.join(names) or 'none'}")
    path = Path(directory) / f"{name}.json"
    try:
        profile = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, ValueError) as error:
        raise CannotRun(f"cannot read the profile {path}: {error}") from None
    if not isinstance(profile, dict):
        raise CannotRun(f"the profile {path} is not a JSON object")
    unknown = set(profile) - PROFILE_FIELDS
    if unknown:
        raise CannotRun(f"the profile {path} has unknown fields {sorted(unknown)}")
    if profile.get("name") != name:
        raise CannotRun(f"the profile {path} names itself {profile.get('name')!r}, not {name!r}")
    if profile.get("status") not in STATUSES:
        raise CannotRun(f"the profile {path} has status {profile.get('status')!r}, not one of {list(STATUSES)}")
    checks = profile.get("checks", [])
    if not isinstance(checks, list) or not all(check in CHECKS for check in checks):
        raise CannotRun(f"the profile {path} names checks {checks}; known checks: {', '.join(CHECKS)}")
    for image in ("mcuboot", "application"):
        _check_options(profile.get(image, {}), f"{path}: {image}")
    keys = profile.get("keys", {})
    if (not isinstance(keys, dict) or set(keys) - set(KEY_RULES)
            or any(value != "forbidden" for value in keys.values())):
        raise CannotRun(f"the profile {path}: keys may set {list(KEY_RULES)} to \"forbidden\" only")
    if profile["status"] != "defined":
        raise CannotRun(f"profile {name} is not yet defined, so no build can pass it")
    return profile


def read_digests(path):
    """{digest: label} of a development-key digest file."""
    try:
        text = Path(path).read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        raise CannotRun(f"cannot read {path}: {getattr(error, 'strerror', None) or error}") from None
    digests = {}
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        digest, _, label = line.partition(" ")
        if not DIGEST.match(digest):
            raise CannotRun(f"{path}, line {number}: not a SHA-256 in hex")
        digests[digest.lower()] = label.strip() or "a development key"
    if not digests:
        raise CannotRun(f"{path} holds no digest, so no development key could be found")
    return digests


def read_config(path):
    config, problem = SETTINGS.read_config(Path(path))
    if problem:
        raise CannotRun(problem)
    return config


def elf_problem(data):
    """Why data is not a whole ELF file, or None. The header as the System V gABI ("ELF Header") defines it: the
    identification, a header of the size of its class, and at least one program or section header table of the
    class's entry size that lies inside the file."""
    if not data.startswith(ELF_MAGIC):
        return "no ELF magic"
    if len(data) < ELF_IDENT_SIZE:
        return "truncated identification"
    layout, order = ELF_CLASSES.get(data[4]), ELF_BYTE_ORDERS.get(data[5])
    if layout is None:
        return f"unknown class {data[4]}"
    if order is None:
        return f"unknown byte order {data[5]}"
    if data[6] != ELF_VERSION:
        return f"unknown version {data[6]}"
    address, header_size, program_entry, section_entry = layout
    if len(data) < header_size:
        return f"truncated header: {len(data)} of {header_size} bytes"
    (_, _, _, _, phoff, shoff, _, ehsize, phentsize, phnum, shentsize, shnum,
     _) = struct.unpack_from(f"{order}HHI{address * 3}IHHHHHH", data, ELF_IDENT_SIZE)
    if ehsize != header_size:
        return f"header size {ehsize}, not {header_size}"
    # A section count of 0 with a table offset means that the count is in the first entry: that entry must exist.
    tables = (("program", phoff, phnum, phentsize, program_entry),
              ("section", shoff, shnum or (1 if shoff else 0), shentsize, section_entry))
    if not any(count for _, _, count, _, _ in tables):
        return "no program or section header table"
    for name, offset, count, size, expected in tables:
        if not count:
            continue
        if size != expected:
            return f"{name} header entries of {size} bytes, not {expected}"
        if offset < header_size or offset + count * size > len(data):
            return f"the {name} header table lies outside the file"
    return None


def read_bytes(path, elf=False):
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        raise CannotRun(f"cannot read {path}: {error.strerror or error}") from None
    problem = elf_problem(data) if elf else None
    if problem:
        raise CannotRun(f"{path} is not a whole ELF file ({problem}): give the MCUboot zephyr.elf")
    if not data:
        raise CannotRun(f"{path} is empty")
    return data


def option_problems(config, section):
    problems = [f"{option} is set: {reason}" for option, reason in section.get("forbidden", {}).items()
                if config.get(option, "n") != "n"]
    problems += [f"{option} is not y: {reason}" for option, reason in section.get("required", {}).items()
                 if config.get(option) != "y"]
    return problems


def key_files(config):
    for option in EMMC_TOOL.KEY_OPTIONS:
        for entry in (part.strip() for part in config.get(option, "").split(",")):
            if entry:
                yield option, entry


def config_development_key_problems(config, development, report_unreadable):
    problems = []
    for option, entry in key_files(config):
        try:
            text = Path(entry).read_text(encoding="utf-8") if os.path.isabs(entry) else None
        except (OSError, UnicodeDecodeError):
            text = None
        if text is None:
            if report_unreadable:
                problems.append(f"{option}: cannot read {entry} to check it for a development key; give an "
                                "absolute path to a readable file")
            continue
        digests = set(EMMC_TOOL.pem_digests(text))
        point, reason = SETTINGS.public_key(entry)
        if point is None:
            # A development key is listed by its public key, which cannot be compared here: fail closed.
            problems.append(f"{option}: {entry} {reason}, so it cannot be checked for a development key; give one "
                            "ECDSA P-256 key per file")
        else:
            digests |= point_digests(point)
        for digest in sorted(digests & set(development)):
            problems.append(f"{option} names {entry}, which holds the development key {development[digest]}")
    return problems


def embedded_keys(data):
    """{digest: offset} of every 65 bytes of data that start 04, read as a P-256 point."""
    found = {}
    position = data.find(b"\x04")
    while 0 <= position <= len(data) - POINT_SIZE:
        for digest in point_digests(data[position:position + POINT_SIZE]):
            found.setdefault(digest, position)
        position = data.find(b"\x04", position + 1)
    return found


def image_key_problems(data, published, development):
    found = embedded_keys(data)
    problems = []
    if published:
        problems += [f"holds the published MCUboot test key {EMMC_TOOL.TEST_KEY_DIGESTS[digest]} at offset "
                     f"0x{offset:x}" for digest, offset in sorted(found.items())
                     if digest in EMMC_TOOL.TEST_KEY_DIGESTS]
    if development:
        problems += [f"holds the development key {development[digest]} at offset 0x{offset:x}"
                     for digest, offset in sorted(found.items()) if digest in development]
    return problems


def evaluate(profile, inputs):
    """Every failure of the build against the profile, each naming its file."""
    configs = {"mcuboot": inputs["mcuboot"], "application": inputs["application"]}
    failures = []
    for image, (path, config) in configs.items():
        problems = option_problems(config, profile.get(image, {}))
        for check in profile.get("checks", []):
            target, function = CHECKS[check]
            if target == image:
                problems += getattr(SETTINGS, function)(config)
        failures += [f"{path}: {problem}" for problem in problems]
    keys = profile.get("keys", {})
    published = keys.get("published-test-keys") == "forbidden"
    development = inputs["development"] if keys.get("development-keys") == "forbidden" else {}
    path, config = configs["mcuboot"]
    if published:
        failures += [f"{path}: {problem}" for problem in EMMC_TOOL.test_key_problems(config)]
    if development:
        failures += [f"{path}: {problem}"
                     for problem in config_development_key_problems(config, development, not published)]
    if published or development:
        for image_path, data in inputs["images"]:
            failures += [f"{image_path}: {problem}" for problem in image_key_problems(data, published, development)]
    return failures


def prepare(arguments):
    if SETTINGS is None:
        raise CannotRun(f"{SETTINGS_PATH} is missing; run the check from a complete Crux checkout")
    if EMMC_TOOL is None:
        raise CannotRun(f"{SETTINGS.EMMC_TOOL_PATH} is missing; run the check from a complete Crux checkout")
    profile = load_profile(arguments.profile_dir, arguments.profile)
    development = {}
    if profile.get("keys", {}).get("development-keys") == "forbidden":
        if arguments.development_key_digests is None:
            raise CannotRun(f"profile {profile['name']} forbids development keys: give their digests with "
                            "--development-key-digests FILE")
        development = read_digests(arguments.development_key_digests)
    inputs = {
        "mcuboot": (arguments.mcuboot_config, read_config(arguments.mcuboot_config)),
        "application": (arguments.app_config, read_config(arguments.app_config)),
        "development": development,
        "images": [(arguments.mcuboot_elf, read_bytes(arguments.mcuboot_elf, elf=True))],
    }
    inputs["images"] += [(path, read_bytes(path)) for path in arguments.mcuboot_image]
    return profile, inputs


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--profile", help="the profile to judge the build by, such as bench")
    parser.add_argument("--profile-dir", type=Path, default=PROFILE_DIR, help="where the profiles are")
    parser.add_argument("--mcuboot-config", required=True, type=Path, help="<build>/mcuboot/zephyr/.config")
    parser.add_argument("--app-config", required=True, type=Path, help="<build>/<application>/zephyr/.config")
    parser.add_argument("--mcuboot-elf", required=True, type=Path, help="<build>/mcuboot/zephyr/zephyr.elf")
    parser.add_argument("--mcuboot-image", action="append", default=[], type=Path,
                        help="the eMMC boot image or signed binary made from the MCUboot ELF; repeatable")
    parser.add_argument("--development-key-digests", type=Path,
                        help="a file outside the repository: one SHA-256 in hex per line, of each development "
                             "key's public key (SubjectPublicKeyInfo DER) or 65-byte public point. A private "
                             "key's DER digest matches only a .config key file holding that same private key")
    arguments = parser.parse_args(argv)
    try:
        profile, inputs = prepare(arguments)
    except CannotRun as error:
        print(f"boot profile check: {error}", file=sys.stderr)
        return 2
    failures = evaluate(profile, inputs)
    if failures:
        for failure in failures:
            print(f"boot profile check failed ({profile['name']}): {failure}", file=sys.stderr)
        return 1
    print(f"Boot profile {profile['name']}: passed (files read only, not booted).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
