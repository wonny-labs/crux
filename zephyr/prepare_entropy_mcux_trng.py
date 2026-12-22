#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate the i.MX RT TRNG driver that serialises its callers with a mutex, without modifying Zephyr.

patches/zephyr/README.md describes the correction. It follows components/web/ports/zephyr/
prepare_header_deadline.py: an exact source hash, the patch applied to a copy in a temporary directory,
and an exact result hash. Two sources are accepted, each with its own patch and result: the driver at the
pinned Zephyr v4.5.0, and the driver at Zephyr v4.4.2, which the wolfSSL bench line still builds on. Any
other driver is refused. zephyr/entropy_mcux_trng_lock.cmake runs it.

  zephyr/prepare_entropy_mcux_trng.py ZEPHYR_BASE OUTPUT
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

PATCHES = Path(__file__).resolve().parents[1] / "patches/zephyr"
# upstream SHA-256: (patch, SHA-256 of the patched driver)
SOURCES = {
    # Zephyr v4.5.0, the pin of west.yml.
    "620b9f16b7745fc3fe25c4fe4235b87aa842771d26341aae13ac2ba3d44b6e26": (
        PATCHES / "entropy-mcux-trng-lock.patch",
        "c864b0405637cb1bf767b3058e239729cc206987de4e8dc114edcbd1750acdf8"),
    # Zephyr v4.4.2, the line of the wolfSSL TLS socket patch.
    "eccf60f5a078013f9370d6c7a640b5c646783fcf7484746b98bc3b760d1d5363": (
        PATCHES / "entropy-mcux-trng-lock-v4.4.2.patch",
        "79c01eec003ed9a29d19022dbd0d474bf107adfe377b48241912e34f3d949c9c"),
}
RELATIVE_SOURCE = Path("drivers/entropy/entropy_mcux_trng.c")
README = "patches/zephyr/README.md#imx-rt-trng-driver-lock"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def prepare(zephyr, output):
    zephyr = zephyr.resolve()
    output = output.resolve()
    if output.is_relative_to(zephyr):
        raise ValueError("the generated driver must stay outside the Zephyr checkout")
    source = (zephyr / RELATIVE_SOURCE).resolve()
    original = source.read_bytes()
    if digest(original) not in SOURCES:
        raise ValueError(f"{source} is not the TRNG driver of Zephyr v4.5.0 or v4.4.2; nothing written")
    patch_file, patched_sha256 = SOURCES[digest(original)]
    patch = patch_file.read_bytes()
    # --no-index isolates application from any enclosing Git worktree.
    with tempfile.TemporaryDirectory(prefix="crux-trng-") as directory:
        work = Path(directory)
        copied = work / RELATIVE_SOURCE
        copied.parent.mkdir(parents=True)
        copied.write_bytes(original)
        frozen_patch = work / "correction.patch"
        frozen_patch.write_bytes(patch)
        for check in (["--check"], []):
            subprocess.run(["git", "apply", "--no-index", *check, "--whitespace=error-all",
                            str(frozen_patch)], cwd=work, check=True)
        corrected = copied.read_bytes()
    if digest(corrected) != patched_sha256:
        raise ValueError("the patched TRNG driver is not the expected one; nothing written")
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(corrected)
    metadata = {
        "upstream_source": str(source),
        "upstream_sha256": digest(original),
        "patch_sha256": digest(patch),
        "generated_sha256": digest(corrected),
        "scope": "one mutex serialises the driver's entropy reads and its power-management re-initialisation",
    }
    output.with_suffix(".json").write_text(json.dumps(metadata, indent=2) + "\n")
    return metadata


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("zephyr", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        prepare(args.zephyr, args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"FAIL: {error}. Use the Zephyr that west.yml pins: see {README}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
