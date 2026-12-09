#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the SPDX document of the MCUboot image against the sysbuild output it describes.

    check-mcuboot-spdx.py --build-dir <sysbuild build> --spdx <folder>/mcuboot-image.spdx

The document is the one that ``scripts/write-mcuboot-spdx.py`` writes. The check passes (exit 0)
only when all of these hold:

* the document parses as SPDX 2.3 tag-value, has the packages ``SPDXRef-mcuboot-image`` and
  ``SPDXRef-mcuboot`` (found by ``SPDXID``, not by ``PackageName``), gives each package one
  ``SPDXID`` that no other package has, has no package tag or ``SPDXID`` after a ``Relationship``
  line or another section inside a package, no text after ``</text>`` on a closing line, and no
  line break character other than LF and CR (for example U+2028 or U+000B) inside a line;
* the image package gives exactly one SHA-256 in ``PackageChecksum``, and it is the SHA-256 of
  ``<build>/mcuboot/zephyr/zephyr.bin``;
* the image package has at least one purl, and each of its purls is ``pkg:generic/mcuboot-image``
  with the package's version and a ``checksum`` qualifier that holds at least one ``sha256:``
  value, every one of which is that SHA-256;
* the image's build record ``<build>/mcuboot/zephyr/zephyr.meta`` (Zephyr
  ``CONFIG_BUILD_OUTPUT_META``) lists one ``mcuboot`` module with one full lowercase commit and no
  ``-dirty``, ``-off`` or other state, and at most one ``vX.Y.Z`` tag;
* the source package's download location is ``NOASSERTION``, ``NONE`` or
  ``git+<url>@<revision>``, and every commit that the package states, in that location and in the
  version of each of its purls, is the recorded commit, and it states at least one;
* the version of both packages is that commit or ``X.Y.Z`` for the recorded ``vX.Y.Z`` tag.

An ``ExternalRef`` is a purl reference when its type field is ``purl`` or any field starts with
``pkg:``, in any case and any category. It must have exactly three fields and a locator that
parses, with each qualifier key once (keys compared in lowercase, empty values included) and made
of letters, digits, ``.``, ``-`` and ``_``. Only the ``checksum`` qualifier is read. An algorithm
name counts as SHA-256 in any case and with or without ``-`` or ``_``, in ``PackageChecksum`` and
in the purl. Hex digests are compared without regard to case. When any
condition does not hold, the check fails closed (exit 1) with one line that names the cause. A
malformed argument, or a build record that is not JSON when PyYAML is missing, is a usage error
(exit 2). Output names files by relative path only. Nothing is written. See
docs/product-composition.md#mcuboot-image.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path
from urllib.parse import unquote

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
LOCATION_COMMIT = re.compile(r"git\+[a-z0-9+.-]+://\S+@([^@\s#]+)(?:#\S*)?")
# Line boundaries of Python's str.splitlines other than LF and CR, which parse_spdx.py handles.
LINE_BREAKS = frozenset("\x0b\x0c\x1c\x1d\x1e\x85  ")
# purl specification (ECMA-427) clause 5.6.6: a key is lowercase ASCII letters, digits, '.', '-'
# and '_', starts with a letter and is not percent-encoded. Keys are lowercased before the test.
QUALIFIER_KEY = re.compile(r"[a-z][a-z0-9._-]*")


class Mismatch(Exception):
    """The document does not describe the build output (exit 1)."""


class UsageError(Exception):
    """An argument or the environment is malformed (exit 2)."""


def one_line(text) -> str:
    return " ".join(str(text).split())


def check_lines(text: str, document: str) -> None:
    """Refuse what parse_spdx.py reads differently from other line-based readers.

    parse_spdx.py splits lines on LF and CR only and drops text after ``</text>`` on the closing
    line. A reader that splits on every Unicode line boundary (Python's str.splitlines does) or
    keeps that text would see other tag-value pairs, so the check refuses both.
    """
    lines = text.replace("\r\n", "\n").replace("\r", "\n").split("\n")
    in_text = False
    for number, line in enumerate(lines, 1):
        found = [character for character in line if character in LINE_BREAKS]
        if found:
            raise Mismatch(f"{document} line {number} holds the line break character "
                           f"U+{ord(found[0]):04X} inside a line")
        if not in_text:
            match = parse_spdx.LINE.match(line)
            if not match or not match.group(2).startswith("<text>"):
                continue
            line, in_text = match.group(2)[len("<text>"):], True
        if "</text>" in line:
            in_text = False
            if line[line.index("</text>") + len("</text>"):].strip():
                raise Mismatch(f"{document} line {number} has text after </text>")


def read_document(path: Path) -> dict:
    """The packages of the document by SPDXID, each tag a list of its values.

    Packages are found by SPDXID, never by PackageName. Each package has one SPDXID, and no two
    packages share one, so no package can stand in for another.
    """
    try:
        text = path.read_text(encoding="utf-8")
        check_lines(text, path.name)
        parse_spdx.parse(text)
        pairs = parse_spdx.read_pairs(text)
    except (OSError, UnicodeDecodeError) as error:
        raise Mismatch(f"cannot read {path.name}: {one_line(getattr(error, 'strerror', error))}") from None
    except parse_spdx.SpdxError as error:
        raise Mismatch(f"{path.name} is not an SPDX 2.3 tag-value document: {one_line(error)}") from None
    packages, current, after_relationship = {}, None, False
    for number, tag, value in pairs:
        if tag == "PackageName":
            current, after_relationship = {}, False
        elif tag in parse_spdx.SECTION_START or tag == "Relationship":
            current, after_relationship = None, tag == "Relationship"
            continue
        if current is None:
            # Whether such a tag still belongs to the package above is not settled here (the
            # repository's parse_spdx.py keeps it there), so refuse rather than guess.
            if tag in parse_spdx.PACKAGE_TAGS or (tag == "SPDXID" and after_relationship):
                raise Mismatch(f"{path.name} line {number}: {tag} follows a Relationship line or "
                               "another section, so its package is ambiguous")
            continue
        if tag == "SPDXID":
            # parse_spdx.py keeps the first SPDXID of a package; a second one, or one that another
            # package already has, would let this reader pick a different package.
            if "SPDXID" in current:
                raise Mismatch(f"{path.name} line {number}: a second SPDXID {value} in the package "
                               f"{current['SPDXID'][0]}")
            if value in packages:
                raise Mismatch(f"{path.name} line {number}: SPDXID {value} is used by two packages")
            packages[value] = current
        current.setdefault(tag, []).append(value)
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
    except OSError as error:
        raise Mismatch(f"cannot read {META}: {one_line(error.strerror)}") from None
    except UnicodeDecodeError:
        raise Mismatch(f"cannot read {META}: not UTF-8 text") from None
    try:
        import yaml  # PyYAML, which west and the Zephyr build install
    except ImportError:
        try:
            record = json.loads(text)
        except json.JSONDecodeError:
            raise UsageError(f"{META} is not JSON, and PyYAML, which reads the block YAML that "
                             "Zephyr writes, is not installed: install west or PyYAML") from None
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


def parse_purl(locator: str, document: str) -> dict:
    """Split a purl as the purl specification's "How to parse" steps do.

    Returns type, namespace, name, version and qualifiers (a dict). The subpath is dropped.
    """
    rest = locator.rpartition("#")[0] if "#" in locator else locator
    rest, _, query = rest.rpartition("?") if "?" in rest else (rest, "", "")
    scheme, _, rest = rest.partition(":")
    rest, at, version = rest.rpartition("@")
    rest = rest.strip("/")
    namespace_and_type, _, name = rest.rpartition("/")
    kind, _, namespace = namespace_and_type.partition("/")
    if scheme.lower() != "pkg" or not at or not version or not name or not kind:
        raise Mismatch(f"{document} has a purl that does not parse with a type, name and version: "
                       f"{one_line(locator)}")
    qualifiers, keys = {}, set()
    for pair in filter(None, query.split("&")):
        key, _, value = pair.partition("=")
        key = key.lower()
        if not QUALIFIER_KEY.fullmatch(key):
            raise Mismatch(f"{document} has a purl with the qualifier key {one_line(key)!r}, "
                           f"which is not letters, digits, '.', '-' or '_': {one_line(locator)}")
        if key in keys:
            # Clause 5.6.6: each key is unique. A key given twice is refused even when one of its
            # values is empty, because readers that drop empty values would see only the other.
            raise Mismatch(f"{document} has a purl that gives the qualifier {key} more than once: "
                           f"{one_line(locator)}")
        keys.add(key)
        if value:
            qualifiers[key] = unquote(value)
    return {"type": kind.lower(), "namespace": unquote(namespace), "name": unquote(name),
            "version": unquote(version), "qualifiers": qualifiers}


def purls(element: dict, document: str) -> list:
    """Every purl of a package.

    An ExternalRef is a purl reference when its type field is ``purl`` or any of its fields
    starts with ``pkg:``, in any case and any category. It must then have exactly the three
    fields of SPDX 2.3 clause 7.21 (category, type, locator) and a locator that parses.
    """
    found = []
    for value in element.get("ExternalRef", []):
        fields = value.split()
        if not (any(field.lower().startswith("pkg:") for field in fields)
                or (len(fields) > 1 and fields[1].lower() == "purl")):
            continue
        if len(fields) != 3:
            raise Mismatch(f"{document} has a purl ExternalRef without exactly three fields "
                           f"(category, type, locator): {one_line(value)}")
        found.append(parse_purl(fields[2], document))
    return found


def is_sha256(algorithm: str) -> bool:
    """SPDX writes SHA256 and purl writes sha256; any case, '-' or '_' counts, so none hides."""
    return algorithm.strip().upper().replace("-", "").replace("_", "") == "SHA256"


def check_image(image: dict, build_dir: Path, document: str) -> str:
    """The image SHA-256, when PackageChecksum and every purl of the image agree with the file."""
    stated = []
    for value in image.get("PackageChecksum", []):
        algorithm, colon, digest = value.partition(":")
        if not colon or not digest.strip():
            raise Mismatch(f"{document} has a malformed PackageChecksum: {one_line(value)}")
        if is_sha256(algorithm):
            stated.append(digest.strip())
    if len(stated) != 1:
        raise Mismatch(f"{document} gives {len(stated)} SHA-256 values for the MCUboot image in "
                       "PackageChecksum, not exactly one")
    actual = image_sha256(build_dir)
    if stated[0].lower() != actual:
        raise Mismatch(f"the SHA-256 of {IMAGE} is {actual}, but {document} gives {stated[0]}")

    found = purls(image, document)
    if not found:
        raise Mismatch(f"{document} gives the MCUboot image no purl")
    versions = image.get("PackageVersion", [])
    for purl in found:
        if (purl["type"], purl["namespace"], purl["name"]) != ("generic", "", "mcuboot-image"):
            raise Mismatch(f"{document} gives the MCUboot image the purl of "
                           f"{purl['type']}/{purl['name']}, not generic/mcuboot-image")
        if purl["version"] not in versions:
            raise Mismatch(f"{document} gives the MCUboot image a purl of version "
                           f"{purl['version']}, not its PackageVersion")
        # Only the "checksum" qualifier is read: purl specification Annex B.3.1 defines no other.
        sums = [entry.partition(":")[2] for entry in purl["qualifiers"].get("checksum", "").split(",")
                if is_sha256(entry.partition(":")[0])]
        if not sums:
            raise Mismatch(f"{document} gives the MCUboot image a purl without a sha256 checksum")
        for digest in sums:
            # Compared without regard to case, as PackageChecksum is above: the purl
            # specification asks for lowercase hex, but the digest is the same either way.
            if digest.lower() != actual:
                raise Mismatch(f"the SHA-256 of {IMAGE} is {actual}, but the purl in {document} "
                               f"gives {digest}")
    return actual


def check_source(source: dict, commit: str, project: str, document: str) -> None:
    """Every commit that the source package states is the commit of the build record."""
    revisions = []
    for value in source.get("PackageDownloadLocation", []):
        if value in ("NOASSERTION", "NONE"):
            continue
        match = LOCATION_COMMIT.fullmatch(value)
        if not match:
            raise Mismatch(f"{document} gives the MCUboot source a PackageDownloadLocation that is "
                           f"not git+<url>@<revision>: {one_line(value)}")
        revisions.append(("PackageDownloadLocation", match.group(1)))
    revisions += [("ExternalRef", purl["version"]) for purl in purls(source, document)]
    if not revisions:
        raise Mismatch(f"{document} states no MCUboot revision in a download location or purl")
    for field, revision in revisions:
        if revision != commit:
            raise Mismatch(f"{META} gives the {project} revision {commit}, but {document} gives "
                           f"{revision} in {field}")


def check(build_dir: Path, spdx: Path, project: str) -> tuple[str, str]:
    """Return the image SHA-256 and the MCUboot commit when the document matches the build."""
    document = spdx.name
    packages = read_document(spdx)
    image = package(packages, "SPDXRef-mcuboot-image", document)
    source = package(packages, "SPDXRef-mcuboot", document)
    actual = check_image(image, build_dir, document)

    record = build_record(build_dir, project)
    commit = record["commit"]
    check_source(source, commit, project, document)

    releases = [match.group(1) for match in map(RELEASE_TAG.fullmatch, record["tags"]) if match]
    if len(releases) > 1:
        raise Mismatch(f"{META} lists more than one release tag for {project}: "
                       f"{', '.join('v' + release for release in releases)}")
    allowed = {commit, *releases}
    for spdx_id, element in (("SPDXRef-mcuboot-image", image), ("SPDXRef-mcuboot", source)):
        for version in element.get("PackageVersion", ["(none)"]):
            if version not in allowed:
                raise Mismatch(f"{document} gives {spdx_id} the version {version}, which is neither "
                               f"the commit nor the vX.Y.Z tag that {META} lists")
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
