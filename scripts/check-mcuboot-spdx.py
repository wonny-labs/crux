#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the SPDX document of the MCUboot image against the sysbuild output it describes.

    check-mcuboot-spdx.py --build-dir <sysbuild build> --spdx <folder>/mcuboot-image.spdx \\
        --manifest <west manifest> --workspace <west workspace> \\
        --supplier "Organization: <product maker>" [--release]

The check regenerates the document from the same inputs as ``scripts/write-mcuboot-spdx.py``,
with the generator's own ``collect`` and ``document`` functions, and passes (exit 0) only when the
document in hand is byte-for-byte equal to the regenerated document. The one free value is the
``Created`` time: it must be an SPDX date ``YYYY-MM-DDThh:mm:ssZ`` (ASCII digits, a real date and
time) on the line where the generator writes it, and the document is regenerated with that value.
The document namespace is a UUID of the rest of the document, so it must match as well.

Every refusal of the generator applies: the image is missing or empty, the build's ``.config``
does not set ``CONFIG_MCUBOOT=y``, the build record ``mcuboot/zephyr/zephyr.meta`` is missing or
malformed, marks MCUboot ``-dirty``, ``-off`` or another state, or lists more than one ``vX.Y.Z``
tag, the recorded commit is not the manifest's pin, or the checkout lacks it. The image SHA-256 is
computed from ``zephyr.bin`` by the generator code that the check runs.

``--release`` checks a release SBOM and refuses the states of Zephyr, other modules and the
workspace that the generator refuses with it. Without it, the document must be a developer SBOM,
and those states are warnings on stderr. A document of one kind fails the check of the other.

When the document differs, the check fails (exit 1) with one line that names the first
difference: a byte order mark, bytes that are not UTF-8, a carriage return, a line break character
inside a line, the first differing line and the line expected there, or a difference at the end.
The message never holds content of the document. That diagnosis never passes a document: the only
pass is byte equality. A document larger than 1 MiB is refused without reading the rest, before
the arguments are checked. A malformed argument is a usage error (exit 2). Nothing is written. See
docs/product-composition.md#mcuboot-image.
"""

from __future__ import annotations

import argparse
import codecs
import importlib.util
import re
import sys
from datetime import datetime
from pathlib import Path

GUIDE = "docs/product-composition.md#mcuboot-image"
IMAGE = "mcuboot/zephyr/zephyr.bin"
# SPDX 2.3 clause 6.9 (Created): YYYY-MM-DDThh:mm:ssZ. [0-9] because \d also matches other digits.
CREATED = re.compile(r"[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z")
PLACEHOLDER = "1970-01-01T00:00:00Z"
# The document is about 2 KB; reading at most 1 MiB keeps a wrong file from filling memory.
MAX_DOCUMENT = 1024 * 1024
# Line boundaries of Python's str.splitlines besides LF and CR, for the diagnostic message only.
LINE_BREAKS = frozenset("\x0b\x0c\x1c\x1d\x1e\x85  ")


def load_writer():
    spec = importlib.util.spec_from_file_location(
        "write_mcuboot_spdx", Path(__file__).resolve().with_name("write-mcuboot-spdx.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


writer = load_writer()


class Mismatch(Exception):
    """The document is not the document of the build output (exit 1)."""


class UsageError(Exception):
    """An argument or the environment is malformed (exit 2)."""


def regenerator(build_dir: Path, manifest: Path, workspace: Path, supplier: str, project: str,
                namespace_prefix: str, *, release: bool):
    """A function from a Created value to the expected bytes, and the facts of the build."""
    try:
        writer.check_arguments(supplier, namespace_prefix, project)
        facts = writer.collect(build_dir, manifest, workspace, project, release=release)
    except writer.UsageError as error:
        raise UsageError(str(error)) from None
    except writer.Refused as error:
        raise Mismatch(str(error)) from None

    def regenerate(created: str) -> bytes:
        return writer.document(facts, supplier, namespace_prefix, created)[0].encode("utf-8")

    return regenerate, facts


def line_index(expected: bytes, prefix: bytes) -> int:
    return next(index for index, line in enumerate(expected.split(b"\n")) if line.startswith(prefix))


def created_value(document: bytes, index: int) -> str:
    """The Created value of the document, on the line where the generator writes it."""
    lines = document.split(b"\n")
    line = lines[index] if index < len(lines) else b""
    value = line[len(b"Created: "):] if line.startswith(b"Created: ") else b""
    problem = f"line {index + 1} is not a Created line with an SPDX date YYYY-MM-DDThh:mm:ssZ"
    try:
        text = value.decode("ascii")
        datetime.strptime(text, "%Y-%m-%dT%H:%M:%SZ")
    except ValueError:  # UnicodeDecodeError is a ValueError
        raise Mismatch(problem) from None
    if not CREATED.fullmatch(text):
        raise Mismatch(problem)
    return text


def encoding_problem(document: bytes) -> str | None:
    """A whole-document reason for a difference, for the message only."""
    if document.startswith(codecs.BOM_UTF8):
        return "the document starts with a byte order mark"
    try:
        text = document.decode("utf-8")
    except UnicodeDecodeError as error:
        return f"the document is not UTF-8 (byte {error.start + 1})"
    if "\r" in text:
        return f"line {text.count(chr(10), 0, text.index(chr(13))) + 1} holds a carriage return"
    return None


def expected_line(line: str) -> str:
    if not line:
        return "a blank line"
    if line.startswith("#"):
        return "a comment line"
    return f"the {line.partition(':')[0]} line"


def difference(document: bytes, expected: bytes) -> str:
    """The first difference between two unequal documents, without their content."""
    problem = encoding_problem(document)
    if problem:
        return problem
    found, wanted = document.decode("utf-8").split("\n"), expected.decode("utf-8").split("\n")
    namespace = line_index(expected, b"DocumentNamespace: ")
    # The namespace is a UUID of the rest, so another difference is the more useful one to name.
    numbers = [number for number in range(min(len(found), len(wanted)))
               if found[number] != wanted[number]]
    numbers = [number for number in numbers if number != namespace] or numbers
    if numbers:
        number = numbers[0]
        breaks = [character for character in found[number] if character in LINE_BREAKS]
        if breaks:
            return f"line {number + 1} holds the line break character U+{ord(breaks[0]):04X}"
        return (f"line {number + 1} differs from the regenerated document, which has "
                f"{expected_line(wanted[number])} there")
    if len(found) > len(wanted):
        return f"the document has text after line {len(wanted) - 1}, where the regenerated one ends"
    if document + b"\n" == expected:
        return "the document lacks the final newline"
    return f"the document ends at line {len(found)}; the regenerated one has {len(wanted) - 1} lines"


def compare(document: bytes, regenerate) -> None:
    """Pass only when the document equals the document regenerated with its own Created value."""
    problem = encoding_problem(document)
    if problem:
        raise Mismatch(problem)
    created = created_value(document, line_index(regenerate(PLACEHOLDER), b"Created: "))
    expected = regenerate(created)
    if document != expected:
        raise Mismatch(difference(document, expected))


def check(build_dir: Path, spdx: Path, manifest: Path, workspace: Path, supplier: str,
          project: str, namespace_prefix: str, *, release: bool) -> dict:
    """Return the facts of the build when the document is its regenerated document."""
    try:
        with spdx.open("rb") as stream:
            document = stream.read(MAX_DOCUMENT + 1)
    except OSError as error:
        raise Mismatch(f"cannot read {spdx.name}: {' '.join(str(error.strerror).split())}") from None
    if len(document) > MAX_DOCUMENT:
        raise Mismatch(f"{spdx.name} is larger than 1 MiB, far more than the document holds")
    regenerate, facts = regenerator(build_dir, manifest, workspace, supplier, project,
                                    namespace_prefix, release=release)
    try:
        compare(document, regenerate)
    except Mismatch as error:
        raise Mismatch(f"{spdx.name}: {error}") from None
    return facts


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build-dir", required=True, type=Path, help="the sysbuild build folder")
    parser.add_argument("--spdx", required=True, type=Path,
                        help="the document that write-mcuboot-spdx.py wrote")
    parser.add_argument("--manifest", required=True, type=Path,
                        help="the west manifest given to write-mcuboot-spdx.py")
    parser.add_argument("--workspace", required=True, type=Path,
                        help="the west workspace given to write-mcuboot-spdx.py")
    parser.add_argument("--supplier", required=True,
                        help="the --supplier given to write-mcuboot-spdx.py")
    parser.add_argument("--project", default="mcuboot", help="the west project name of MCUboot")
    parser.add_argument("--namespace-prefix", default=writer.NAMESPACE_PREFIX,
                        help="the --namespace-prefix given to write-mcuboot-spdx.py")
    parser.add_argument("--release", action="store_true",
                        help="check a release SBOM, as write-mcuboot-spdx.py --release writes it, "
                             "and refuse the states that it refuses. Without it, the document must "
                             "be a developer SBOM")
    args = parser.parse_args(argv)
    try:
        facts = check(args.build_dir, args.spdx, args.manifest, args.workspace, args.supplier,
                      args.project, args.namespace_prefix, release=args.release)
    except UsageError as error:
        print(f"check-mcuboot-spdx: {error}. See {GUIDE}.", file=sys.stderr)
        return 2
    except Mismatch as error:
        print(f"check-mcuboot-spdx: failed: {error}. See {GUIDE}.", file=sys.stderr)
        return 1
    for message in writer.developer_messages(facts):
        print(f"check-mcuboot-spdx: {message}", file=sys.stderr)
    kind = "" if facts["release"] else " (developer SBOM, not a release SBOM)"
    print(f"MCUboot SBOM matches the build{kind}: {IMAGE} SHA-256 {facts['image']['sha256']}, "
          f"MCUboot {facts['source']['commit']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
