#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the SPDX document of the MCUboot image against the sysbuild output it describes.

    check-mcuboot-spdx.py --build-dir <sysbuild build> --spdx <folder>/mcuboot-image.spdx

The document is the one that ``scripts/write-mcuboot-spdx.py`` writes. The check passes (exit 0)
only when

* the ``SPDXRef-mcuboot-image`` package gives exactly one SHA-256, and it is the SHA-256 of
  ``<build>/mcuboot/zephyr/zephyr.bin``;
* the image's build record ``<build>/mcuboot/zephyr/zephyr.meta`` (Zephyr
  ``CONFIG_BUILD_OUTPUT_META``) gives the MCUboot module a clean commit, with no ``-dirty`` or
  ``-off`` state;
* every commit that the ``SPDXRef-mcuboot`` package states, in its download location and its
  purl, is that commit, and it states at least one;
* the version of both packages is that commit or ``X.Y.Z`` for a tag ``vX.Y.Z`` that the build
  record lists.

Anything else fails closed (exit 1) with one line that names the cause. A malformed argument, or
a block-YAML build record without PyYAML, is a usage error (exit 2). Output names files by
relative path only. Nothing is written. See docs/product-composition.md#mcuboot-image.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "framework/release"))
import parse_spdx  # noqa: E402

GUIDE = "docs/product-composition.md#mcuboot-image"
IMAGE = "mcuboot/zephyr/zephyr.bin"
META = "mcuboot/zephyr/zephyr.meta"
META_FIX = "build with -Dmcuboot_CONFIG_BUILD_OUTPUT_META=y"
# A revision in zephyr.meta: the commit, then the states that Zephyr's scripts/zephyr_module.py
# appends ("-dirty", "-off" and, with state propagation, "-extra").
META_REVISION = re.compile(r"([0-9a-f]{40})((?:-[a-z]+)*)")
RELEASE_TAG = re.compile(r"v(\d+\.\d+\.\d+)")
LOCATION_COMMIT = re.compile(r"git\+\S+@([^@\s]+)")
PURL_VERSION = re.compile(r"PACKAGE-MANAGER purl pkg:[^@\s]+@([^?#\s]+)")


class Mismatch(Exception):
    """The document does not describe the build output (exit 1)."""


class UsageError(Exception):
    """An argument or the environment is malformed (exit 2)."""


def one_line(text) -> str:
    return " ".join(str(text).split())


def read_document(path: Path) -> dict:
    """The packages of the document by SPDXID, each tag a list of its values."""
    try:
        text = path.read_text(encoding="utf-8")
        parse_spdx.parse(text)
        pairs = parse_spdx.read_pairs(text)
    except (OSError, UnicodeDecodeError) as error:
        raise Mismatch(f"cannot read {path.name}: {one_line(getattr(error, 'strerror', error))}") from None
    except parse_spdx.SpdxError as error:
        raise Mismatch(f"{path.name} is not an SPDX 2.3 tag-value document: {one_line(error)}") from None
    packages, current = {}, None
    for _number, tag, value in pairs:
        if tag == "PackageName":
            current = {}
        elif tag in parse_spdx.SECTION_START or tag == "Relationship":
            current = None
            continue
        if current is None:
            continue
        current.setdefault(tag, []).append(value)
        if tag == "SPDXID":
            packages[value] = current
    return packages


def package(packages: dict, spdx_id: str, document: str) -> dict:
    if spdx_id not in packages:
        raise Mismatch(f"{document} has no package {spdx_id}")
    return packages[spdx_id]


def image_sha256(build_dir: Path) -> str:
    path = build_dir / IMAGE
    if not path.is_file() or path.stat().st_size == 0:
        raise Mismatch(f"no MCUboot image {IMAGE} in the build folder, or it is empty")
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def build_record(build_dir: Path, project: str) -> dict:
    """The clean commit and the tags of the MCUboot module in zephyr.meta."""
    try:
        text = (build_dir / META).read_text(encoding="utf-8")
    except FileNotFoundError:
        raise Mismatch(f"no build record {META}, so the built MCUboot revision is unknown: "
                       f"{META_FIX}") from None
    except (OSError, UnicodeDecodeError) as error:
        raise Mismatch(f"cannot read {META}: {one_line(error)}") from None
    try:
        import yaml  # PyYAML, which west and the Zephyr build install
    except ImportError:
        try:
            record = json.loads(text)
        except json.JSONDecodeError:
            raise UsageError(f"PyYAML is needed to read {META}: install west or PyYAML") from None
    else:
        try:
            record = yaml.safe_load(text)
        except yaml.YAMLError as error:
            raise Mismatch(f"{META} is not valid YAML: {one_line(error)}") from None
    modules = record.get("modules") if isinstance(record, dict) else None
    if not isinstance(modules, list):
        raise Mismatch(f"{META} has no list of modules: {META_FIX}")
    found = [item for item in modules if isinstance(item, dict) and item.get("name") == project]
    if len(found) != 1:
        raise Mismatch(f"{META} lists no module {project} (or more than one)")
    revision = found[0].get("revision")
    match = META_REVISION.fullmatch(revision) if isinstance(revision, str) else None
    if not match:
        raise Mismatch(f"{META} gives the {project} revision {one_line(revision)!r}, not a Git commit")
    states = "-".join(state for state in match.group(2).split("-") if state)
    if states:
        raise Mismatch(f"{META} marks {project} {states}: the image was not built from a clean "
                       "checkout at the manifest's revision")
    tags = found[0].get("tags") or []
    if not isinstance(tags, list):
        raise Mismatch(f"{META} gives the {project} tags in a form that is not a list")
    return {"commit": match.group(1), "tags": [str(tag) for tag in tags]}


def check(build_dir: Path, spdx: Path, project: str) -> tuple[str, str]:
    """Return the image SHA-256 and the MCUboot commit when the document matches the build."""
    document = spdx.name
    packages = read_document(spdx)
    image = package(packages, "SPDXRef-mcuboot-image", document)
    source = package(packages, "SPDXRef-mcuboot", document)

    stated = [value.split(":", 1)[1].strip() for value in image.get("PackageChecksum", [])
              if value.split(":", 1)[0].strip() == "SHA256"]
    if len(stated) != 1:
        raise Mismatch(f"{document} gives {len(stated)} SHA-256 values for the MCUboot image, "
                       "not exactly one")
    actual = image_sha256(build_dir)
    if stated[0].lower() != actual:
        raise Mismatch(f"the SHA-256 of {IMAGE} is {actual}, but {document} gives {stated[0]}")

    record = build_record(build_dir, project)
    commit = record["commit"]
    revisions = [(field, match.group(1))
                 for field, pattern in (("PackageDownloadLocation", LOCATION_COMMIT),
                                        ("ExternalRef", PURL_VERSION))
                 for value in source.get(field, [])
                 for match in [pattern.fullmatch(value)] if match]
    if not revisions:
        raise Mismatch(f"{document} states no MCUboot revision in a download location or purl")
    for field, revision in revisions:
        if revision.lower() != commit:
            raise Mismatch(f"{META} gives the {project} revision {commit}, but {document} gives "
                           f"{revision} in {field}")

    allowed = {commit} | {match.group(1) for match in map(RELEASE_TAG.fullmatch, record["tags"])
                          if match}
    for spdx_id, element in (("SPDXRef-mcuboot-image", image), ("SPDXRef-mcuboot", source)):
        for version in element.get("PackageVersion", ["(none)"]):
            if version not in allowed:
                raise Mismatch(f"{document} gives {spdx_id} the version {version}, which is neither "
                               f"the commit nor a vX.Y.Z tag that {META} lists")
    return actual, commit


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build-dir", required=True, type=Path, help="the sysbuild build folder")
    parser.add_argument("--spdx", required=True, type=Path,
                        help="the document that write-mcuboot-spdx.py wrote")
    parser.add_argument("--project", default="mcuboot",
                        help="the module name of MCUboot in zephyr.meta")
    args = parser.parse_args(argv)
    try:
        sha256, commit = check(args.build_dir, args.spdx, args.project)
    except UsageError as error:
        print(f"check-mcuboot-spdx: {error}. See {GUIDE}.", file=sys.stderr)
        return 2
    except Mismatch as error:
        print(f"check-mcuboot-spdx: failed: {error}. See {GUIDE}.", file=sys.stderr)
        return 1
    print(f"MCUboot SBOM matches the build: {IMAGE} SHA-256 {sha256}, MCUboot {commit}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
