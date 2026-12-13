#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Assemble a release bundle: the lock, the pin report and a release manifest.

The manifest follows the one schema, docs/schemas/release-manifest.schema.json, and
scripts/check-release-bundle.py checks the bundle. The bundle holds hashes and identities only. The image,
``.elf`` and ``.map`` files never enter it: ``zephyr.bin`` is read to hash it, and the bundle records the hash
and the ``firmware_identity`` of the build with its algorithm, crux-firmware-identity-v2
(docs/product-composition.md, "Identity"; scripts/firmware_identity.py). The workspace path itself is not
recorded.

The manifest also records the SHA-256 of each ``.spdx`` file that ``west spdx`` wrote
(``spdx_hashes``, specification criterion 35). The SPDX files stay outside the bundle: they
hold absolute build paths, which scripts/check-release-bundle.py refuses in a bundle item.

The schema leaves the forms of a product's version, tag and toolchain open and keeps product fields under
``extensions``. This release takes the forms below, and the assembler refuses metadata of another form:
``product_version`` X.Y.Z+N, ``release_tag`` vX.Y.Z, ``sdk_version`` X.Y.Z, ``runner_image`` one name, and
``security_counter`` an integer of 0 or more, recorded as ``extensions.security_counter``. There is no
default target.
"""

import argparse
import hashlib
import json
import pathlib
import re
import shutil
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))

import firmware_identity  # noqa: E402

MANIFEST = "release-manifest.json"
LOCK_NAME = "west.lock.yml"
PINS_NAME = "pins-report.txt"
REQUIRED_METADATA = (
    "product_version",
    "security_counter",
    "release_tag",
    "sdk_version",
    "runner_image",
    "target",
)
METADATA_FORMS = {
    "product_version": re.compile(r"[0-9]+\.[0-9]+\.[0-9]+\+[0-9]+"),
    "release_tag": re.compile(r"v[0-9]+\.[0-9]+\.[0-9]+"),
    "sdk_version": re.compile(r"[0-9]+\.[0-9]+\.[0-9]+"),
    "runner_image": re.compile(r"[A-Za-z0-9._-]+"),
}


def metadata_problems(metadata):
    """Name each metadata value that does not have this release's form."""
    problems = [
        f"{key} {metadata[key]!r} does not match {form.pattern}"
        for key, form in METADATA_FORMS.items()
        if not isinstance(metadata[key], str) or not form.fullmatch(metadata[key])
    ]
    counter = metadata["security_counter"]
    if isinstance(counter, bool) or not isinstance(counter, int) or counter < 0:
        problems.append(f"security_counter {counter!r} must be an integer of 0 or more")
    return problems


def sha256_file(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def spdx_hashes(spdx_dir):
    """The SHA-256 of each ``.spdx`` file of a folder, by base name."""
    files = sorted(pathlib.Path(spdx_dir).glob("*.spdx"))
    if not files:
        raise ValueError(f"no .spdx file in {pathlib.Path(spdx_dir).name}")
    return {path.name: sha256_file(path) for path in files}


def assemble(build_dir, lock_path, pins_report, out_dir, metadata=None, *, spdx_dir):
    """Write the bundle into ``out_dir`` and return it.

    ``metadata`` carries product_version, security_counter, release_tag, sdk_version, runner_image and
    target. ``spdx_dir`` is the folder of the ``.spdx`` files of the build.
    """
    metadata = dict(metadata or {})
    missing = [key for key in REQUIRED_METADATA if key not in metadata]
    if missing:
        raise ValueError(f"missing release metadata: {', '.join(missing)}")
    problems = metadata_problems(metadata)
    if problems:
        raise ValueError("release metadata: " + "; ".join(problems))
    target = metadata["target"]
    sbom = spdx_hashes(spdx_dir)

    build = pathlib.Path(build_dir)
    image = (build / "zephyr" / "zephyr.bin").read_bytes()
    config = (build / "zephyr" / ".config").read_bytes()
    topdir = firmware_identity.west_topdir(build)

    out = pathlib.Path(out_dir)
    if out.exists() and any(out.iterdir()):
        raise ValueError(f"{out} is not empty")
    out.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(lock_path, out / LOCK_NAME)
    shutil.copyfile(pins_report, out / PINS_NAME)

    image_sha256 = hashlib.sha256(image).hexdigest()
    manifest = {
        "schema_version": 1,
        "identity_algorithm": firmware_identity.ALGORITHM,
        "product_version": metadata["product_version"],
        "release_tag": metadata["release_tag"],
        "toolchain_version": metadata["sdk_version"],
        "build_image": metadata["runner_image"],
        "target": target,
        "bundle_hashes": {
            name: sha256_file(out / name) for name in sorted((LOCK_NAME, PINS_NAME))
        },
        "spdx_hashes": sbom,
        "image_sha256": image_sha256,
        "firmware_identity": firmware_identity.firmware_identity(image_sha256, config, target, topdir),
        "extensions": {"security_counter": metadata["security_counter"]},
    }
    (out / MANIFEST).write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    return out


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--lock", required=True)
    parser.add_argument("--pins-report", required=True)
    parser.add_argument("--out-dir", required=True)
    parser.add_argument("--spdx-dir", required=True, help="folder with the .spdx files")
    parser.add_argument("--product-version", required=True)
    parser.add_argument("--security-counter", type=int, required=True)
    parser.add_argument("--release-tag", required=True)
    parser.add_argument("--sdk-version", required=True)
    parser.add_argument("--runner-image", required=True)
    parser.add_argument("--target", required=True, help="the build target, such as a Zephyr board target")
    args = parser.parse_args(argv)
    metadata = {
        "product_version": args.product_version,
        "security_counter": args.security_counter,
        "release_tag": args.release_tag,
        "sdk_version": args.sdk_version,
        "runner_image": args.runner_image,
        "target": args.target,
    }
    try:
        out = assemble(
            args.build_dir, args.lock, args.pins_report, args.out_dir, metadata,
            spdx_dir=args.spdx_dir,
        )
    except (OSError, ValueError) as error:
        print(f"assemble_bundle: {error}", file=sys.stderr)
        return 1
    print(f"bundle written to {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
