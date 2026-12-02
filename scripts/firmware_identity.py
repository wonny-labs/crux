#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The firmware identity crux-firmware-identity-v2: its one implementation.

The definition is in docs/product-composition.md, section "Identity". Every tool that computes the identity
imports this module: scripts/record-build-provenance.py, scripts/framework/budgets/collect.py, the release
scripts in scripts/framework/release/, and the image build through framework/cmake/image_identity.cmake.

Command line, for the image build:

    firmware_identity.py configuration-sha256 <.config> [<west topdir>]

prints the ``configuration_sha256`` of the identity record. Without a west topdir, nothing is mapped.

The module needs only the standard library. ``west_topdir`` imports PyYAML when it is called.
"""

import argparse
import hashlib
import json
import pathlib
import re
import sys

ALGORITHM = "crux-firmware-identity-v2"
BUILD_INFO = "build_info.yml"
DISABLED_OPTION = re.compile(rb"# CONFIG_[A-Za-z0-9_]+ is not set")


def normalised_config(content):
    """Keep what Kconfig decided. Comments can name workspace paths; blank lines mean nothing."""
    kept = [line for line in content.splitlines()
            if line and (not line.startswith(b"#") or DISABLED_OPTION.fullmatch(line))]
    return b"".join(line + b"\n" for line in kept)


def workspace_mapped_config(content, topdir):
    """Return the normalised configuration with the west workspace written as WEST_TOPDIR.

    Some Kconfig string values hold absolute paths inside the workspace (Zephyr's TF_PSA_CRYPTO_MODULE_DIR and
    TF_PSA_CRYPTO_DISPATCH_DIR), so the normalised configuration differs between workspace paths. Every value is
    kept; only the workspace prefix after a double quote is replaced, with the token that Zephyr's
    -fmacro-prefix-map uses for the same directory. An empty topdir maps nothing.
    """
    config = normalised_config(content)
    root = (topdir.encode() if isinstance(topdir, str) else topdir).rstrip(b"/")
    if not root:
        return config
    return config.replace(b'"' + root + b"/", b'"WEST_TOPDIR/').replace(
        b'"' + root + b'"', b'"WEST_TOPDIR"'
    )


def configuration_sha256(content, topdir):
    """The configuration_sha256 field of the identity record."""
    return hashlib.sha256(workspace_mapped_config(content, topdir)).hexdigest()


def west_topdir(build_dir):
    """Return the west workspace of a build, as west build recorded it in build_info.yml.

    Zephyr's llext-edk.cmake reads WEST_TOPDIR back from the same key. A build without it (not made by
    west build) is refused, so that no identity is computed with the workspace path left in.
    """
    path = pathlib.Path(build_dir) / BUILD_INFO
    try:
        text = path.read_text()
    except FileNotFoundError:
        raise ValueError(f"no {BUILD_INFO} in the build directory: build it with west build") from None
    try:
        import yaml  # PyYAML, which west installs
    except ImportError:
        raise ValueError(f"PyYAML is needed to read {BUILD_INFO}: install west or PyYAML") from None
    try:
        info = yaml.safe_load(text)
    except yaml.YAMLError as error:
        raise ValueError(f"{BUILD_INFO} does not parse: {error}") from None
    west = info.get("west") if isinstance(info, dict) else None
    topdir = west.get("topdir") if isinstance(west, dict) else None
    if not isinstance(topdir, str) or not topdir:
        raise ValueError(f"{BUILD_INFO} names no west topdir: build it with west build")
    return topdir


def firmware_identity_record(image_sha256, config, target, topdir):
    """The identity record of an image and its .config, built in the west workspace topdir."""
    return {
        "algorithm": ALGORITHM,
        "target": target,
        "image_sha256": image_sha256,
        "configuration_sha256": configuration_sha256(config, topdir),
    }


def firmware_digest(record):
    """The SHA-256 of the record as JSON with sorted keys and the separators , and :."""
    return hashlib.sha256(json.dumps(record, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def firmware_identity(image_sha256, config, target, topdir):
    """The firmware_identity value: the digest of the identity record."""
    return firmware_digest(firmware_identity_record(image_sha256, config, target, topdir))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    config_hash = commands.add_parser("configuration-sha256", help="print configuration_sha256 of a .config")
    config_hash.add_argument("config", type=pathlib.Path)
    config_hash.add_argument("topdir", nargs="?", default="")
    args = parser.parse_args(argv)
    try:
        content = args.config.read_bytes()
    except OSError as error:
        print(f"firmware_identity: cannot read {args.config}: {error.strerror}", file=sys.stderr)
        return 2
    print(configuration_sha256(content, args.topdir))
    return 0


if __name__ == "__main__":
    sys.exit(main())
