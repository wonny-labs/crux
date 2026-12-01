#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the two SBOM outputs that `west spdx` writes for one build.

    check-spdx-output.py --spdx2 build/app/spdx --spdx3 build/app/spdx3

SPDX 2.3 (tag-value, `*.spdx`) is the input of the release gates. SPDX 3.0 (`--spdx-version 3.0`,
spec version 3.0.1, JSON-LD, `*.jsonld`) is the copy for outward use. See the SBOM section of
docs/product-composition.md.

The check refuses a pair when

* a folder lacks one of the documents app, zephyr, build and modules-deps, holds a document of the
  other version, or holds a file that is not a known document (sdk is allowed);
* a 2.3 document does not start with `SPDXVersion: SPDX-2.3` or lacks `SPDXID: SPDXRef-DOCUMENT` or
  `DocumentNamespace:`;
* a 3.0 document is not a JSON object with the SPDX 3.0.1 `@context` and a `@graph` list, does not
  hold exactly one SpdxDocument, or has no CreationInfo or one with a specVersion other than 3.0.1;
* an ExternalMap `locationHint` names a document that is not in the folder;
* the package names of the two outputs differ.

It checks structure only. It does not validate against the SPDX JSON Schema or the SHACL shapes
of the SPDX model, and it does not judge the content: suppliers, identifiers or licences.

Exit status: 0 for a valid pair, 1 for a refused pair, 2 for a usage error.
"""

import argparse
import json
import pathlib
import re
import sys

DOCUMENTS = ("app", "zephyr", "build", "modules-deps")
OPTIONAL_DOCUMENTS = ("sdk",)
CONTEXT = "https://spdx.org/rdf/3.0.1/spdx-context.jsonld"
SPEC_VERSION = "3.0.1"
SUFFIX_2 = ".spdx"
SUFFIX_3 = ".jsonld"


def node_type(node):
    return node.get("type", node.get("@type"))


def walk(value):
    """Yield every JSON object in value, nested ones included."""
    if isinstance(value, dict):
        yield value
        for item in value.values():
            yield from walk(item)
    elif isinstance(value, list):
        for item in value:
            yield from walk(item)


def check_folder(folder, suffix, problems):
    """Return the document paths of folder, by name, after checking the set of files."""
    found = {}
    for path in sorted(folder.iterdir()):
        name = path.name[:-len(suffix)] if path.name.endswith(suffix) else None
        if not path.is_file() or name not in DOCUMENTS + OPTIONAL_DOCUMENTS:
            problems.append(f"{path}: not an SPDX {suffix} document of west spdx")
            continue
        found[name] = path
    for name in DOCUMENTS:
        if name not in found:
            problems.append(f"{folder / (name + suffix)}: missing")
    return found


def check_spdx2(path, problems):
    """Check one 2.3 tag-value document and return its package names."""
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        problems.append(f"{path}: cannot read as UTF-8 text ({error})")
        return set()
    if not text.startswith("SPDXVersion: SPDX-2.3\n"):
        problems.append(f"{path}: does not start with SPDXVersion: SPDX-2.3")
    if not re.search(r"^SPDXID: SPDXRef-DOCUMENT$", text, re.MULTILINE):
        problems.append(f"{path}: has no SPDXID: SPDXRef-DOCUMENT")
    if not re.search(r"^DocumentNamespace: \S+$", text, re.MULTILINE):
        problems.append(f"{path}: has no DocumentNamespace")
    return set(re.findall(r"^PackageName: (.+)$", text, re.MULTILINE))


def check_spdx3(path, folder, problems):
    """Check one 3.0 JSON-LD document and return its package names."""
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as error:
        problems.append(f"{path}: cannot read as JSON ({error})")
        return set()
    if not isinstance(document, dict):
        problems.append(f"{path}: is not a JSON object")
        return set()
    if document.get("@context") != CONTEXT:
        problems.append(f"{path}: @context is not {CONTEXT}")
    graph = document.get("@graph")
    if not isinstance(graph, list):
        problems.append(f"{path}: has no @graph list")
        return set()
    nodes = list(walk(graph))
    spdx_documents = [n for n in nodes if node_type(n) == "SpdxDocument"]
    if len(spdx_documents) != 1:
        problems.append(f"{path}: holds {len(spdx_documents)} SpdxDocument elements, not one")
    creation = [n for n in nodes if node_type(n) == "CreationInfo"]
    if not creation:
        problems.append(f"{path}: has no CreationInfo")
    for info in creation:
        if info.get("specVersion") != SPEC_VERSION:
            problems.append(f"{path}: CreationInfo specVersion is {info.get('specVersion')!r}, "
                            f"not {SPEC_VERSION}")
    for external in (n for n in nodes if node_type(n) == "ExternalMap"):
        hint = external.get("locationHint")
        if isinstance(hint, str) and hint.startswith("./") and not (folder / hint[2:]).is_file():
            problems.append(f"{path}: imports {hint}, which is not in {folder}")
    return {n["name"] for n in nodes
            if node_type(n) == "software_Package" and isinstance(n.get("name"), str)}


def check(spdx2_dir, spdx3_dir):
    """Return the list of problems of the pair. An empty list means a valid pair."""
    spdx2_dir = pathlib.Path(spdx2_dir)
    spdx3_dir = pathlib.Path(spdx3_dir)
    problems = []
    packages2 = set()
    for path in check_folder(spdx2_dir, SUFFIX_2, problems).values():
        packages2 |= check_spdx2(path, problems)
    packages3 = set()
    for path in check_folder(spdx3_dir, SUFFIX_3, problems).values():
        packages3 |= check_spdx3(path, spdx3_dir, problems)
    for name in sorted(packages2 - packages3):
        problems.append(f"package {name} is in the SPDX 2.3 output but not in the SPDX 3.0 output")
    for name in sorted(packages3 - packages2):
        problems.append(f"package {name} is in the SPDX 3.0 output but not in the SPDX 2.3 output")
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--spdx2", required=True, type=pathlib.Path,
                        help="folder of the SPDX 2.3 output (west spdx default)")
    parser.add_argument("--spdx3", required=True, type=pathlib.Path,
                        help="folder of the SPDX 3.0 output (west spdx --spdx-version 3.0)")
    args = parser.parse_args(argv)
    for folder in (args.spdx2, args.spdx3):
        if not folder.is_dir():
            print(f"error: {folder} is not a folder. Run west spdx first. "
                  "See docs/product-composition.md#sbom.", file=sys.stderr)
            return 2
    problems = check(args.spdx2, args.spdx3)
    for problem in problems:
        print(f"error: {problem}", file=sys.stderr)
    if problems:
        print("SBOM outputs refused. See docs/product-composition.md#sbom.", file=sys.stderr)
        return 1
    print(f"SBOM outputs valid: SPDX 2.3 in {args.spdx2}, SPDX {SPEC_VERSION} in {args.spdx3}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
