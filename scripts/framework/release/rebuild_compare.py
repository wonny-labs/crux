#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare a rebuild with the release record.

The record is a release manifest (docs/schemas/release-manifest.schema.json). A rebuild at another
workspace path must give the same ``zephyr.bin`` (``image_sha256``) and the same ``firmware_identity``,
crux-firmware-identity-v2 (docs/product-composition.md, "Identity"; scripts/firmware_identity.py). Nothing
else is compared: ``build_id``, ``.elf``, ``.map`` and the whole ``.config`` differ between paths.

A record of another identity definition, such as one without ``identity_algorithm``
(crux-firmware-identity-v1), fails: its identity cannot be compared, so the comparison reports that
instead of a difference. Its ``zephyr.bin`` hash is still compared. There is no default target.
"""

import argparse
import hashlib
import json
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))

import firmware_identity  # noqa: E402


def compare(record, build_dir, target):
    """Return one message per difference, and an empty list when both values match."""
    build = pathlib.Path(build_dir)
    image = (build / "zephyr" / "zephyr.bin").read_bytes()
    config = (build / "zephyr" / ".config").read_bytes()
    image_sha256 = hashlib.sha256(image).hexdigest()
    rebuilt = {
        "image_sha256": image_sha256,
        "firmware_identity": firmware_identity.firmware_identity(
            image_sha256, config, target, firmware_identity.west_topdir(build)
        ),
    }
    problems = []
    algorithm = record.get("identity_algorithm")
    if algorithm != firmware_identity.ALGORITHM:
        recorded = algorithm or "not recorded, so crux-firmware-identity-v1"
        problems.append(
            f"identity_algorithm: record {recorded}, rebuild {firmware_identity.ALGORITHM}; "
            "the identities cannot be compared, make the record again at this revision"
        )
        del rebuilt["firmware_identity"]
    problems += [
        f"{field} differs: record {record.get(field)}, rebuild {value}"
        for field, value in rebuilt.items()
        if record.get(field) != value
    ]
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--record", required=True, help="a release-manifest.json")
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--target", required=True, help="the build target of the record")
    args = parser.parse_args(argv)
    try:
        record = json.loads(pathlib.Path(args.record).read_text())
        problems = compare(record, args.build_dir, args.target)
    except (OSError, ValueError) as error:
        print(f"rebuild_compare: {error}", file=sys.stderr)
        return 1
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    print("rebuild matches the record")
    return 0


if __name__ == "__main__":
    sys.exit(main())
