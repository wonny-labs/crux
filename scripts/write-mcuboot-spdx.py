#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write the SPDX 2.3 document of the MCUboot image of a sysbuild build.

    write-mcuboot-spdx.py --build-dir <sysbuild build> --manifest <west manifest> \\
        --workspace <west workspace> --supplier "Organization: <product maker>" \\
        --output <folder>/mcuboot-image.spdx

The document is SPDX 2.3 tag-value, the form of the SPDX 2.3 output of ``west spdx``. It holds
two packages and their relationships:

* ``mcuboot-image``: the built image ``<build>/mcuboot/zephyr/zephyr.bin``, with its SHA-256, the
  supplier given by ``--supplier``, the version of the MCUboot source, and a ``pkg:generic`` purl
  that carries the SHA-256;
* ``mcuboot``: the MCUboot source at the revision that the west manifest pins, with the version
  of an exact ``vX.Y.Z`` tag on that commit (the commit itself otherwise), a VCS download
  location, a ``pkg:github`` purl and the GitHub owner as supplier when the pinned URL is on
  ``github.com``, and ``Apache-2.0`` as the declared licence when the checkout's ``LICENSE`` file
  is the Apache License 2.0;
* ``SPDXRef-DOCUMENT DESCRIBES SPDXRef-mcuboot-image`` and
  ``SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot``.

It refuses (exit 1) and writes nothing when the image is missing or empty, when the build's
``.config`` does not mark it as the MCUboot image (``CONFIG_MCUBOOT=y``), when the manifest has
no such project, or when the checkout is not at the pinned commit or is not clean. A malformed
argument, a malformed ``SOURCE_DATE_EPOCH`` or an output folder that holds the SPDX 2.3 or
SPDX 3.0 documents of ``west spdx`` is a usage error (exit 2): ``check-spdx-output.py`` refuses
an extra file there.

``Created`` is ``SOURCE_DATE_EPOCH`` when it is set, so the same inputs give the same bytes; the
document namespace is a version 5 UUID of the rest of the document. The document holds no
absolute path. Nothing is uploaded. See docs/product-composition.md#mcuboot-image.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import uuid
from datetime import datetime, timezone
from pathlib import Path

GUIDE = "docs/product-composition.md#mcuboot-image"
# The documents of west spdx in both forms, SPDX 2.3 (.spdx) and SPDX 3.0 (.jsonld).
WEST_SPDX_DOCUMENTS = tuple(f"{name}{suffix}" for suffix in (".spdx", ".jsonld")
                            for name in ("app", "zephyr", "build", "modules-deps", "sdk"))
RELEASE_TAG = re.compile(r"v(\d+\.\d+\.\d+)")
GITHUB = re.compile(r"https://github\.com/([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+?)(?:\.git)?/?")
SUPPLIER = re.compile(r"(?:Organization|Person): \S.*")
CREATOR = "Tool: crux-write-mcuboot-spdx-1"  # SPDX 2.3 clause 6.8: toolidentifier-version


class Refused(Exception):
    """The inputs do not identify one MCUboot image built from the pinned source (exit 1)."""


class UsageError(Exception):
    """An argument or the environment is malformed (exit 2)."""


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_manifest(path: Path) -> dict:
    """Read a west manifest. JSON is valid YAML, so it is read without PyYAML as well."""
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        raise Refused(f"cannot read the manifest {path.name}: {error}") from None
    try:
        import yaml  # PyYAML, which west installs
    except ImportError:
        try:
            return json.loads(text)
        except json.JSONDecodeError:
            raise UsageError(f"PyYAML is needed to read {path.name}: install west or PyYAML") from None
    try:
        return yaml.safe_load(text)
    except yaml.YAMLError as error:
        raise Refused(f"{path.name} is not valid YAML: {error}") from None


def manifest_project(path: Path, name: str) -> dict:
    """Return the url, revision and path of one project of a west manifest."""
    data = load_manifest(path)
    manifest = data.get("manifest") if isinstance(data, dict) else None
    if not isinstance(manifest, dict):
        raise Refused(f"{path.name} has no manifest section")
    defaults = manifest.get("defaults") or {}
    remotes = {remote.get("name"): remote.get("url-base") for remote in manifest.get("remotes") or []}
    project = next((item for item in manifest.get("projects") or [] if item.get("name") == name), None)
    if project is None:
        raise Refused(f"{path.name} has no project {name}. Pass the frozen manifest of the release "
                      "or Crux's west.yml")
    url = project.get("url")
    if not url:
        base = remotes.get(project.get("remote") or defaults.get("remote"))
        if base:
            url = f"{base}/{project.get('repo-path', name)}"
    revision = project.get("revision") or defaults.get("revision")
    if not url or not revision:
        raise Refused(f"project {name} in {path.name} has no URL or no revision")
    return {"name": name, "url": url, "revision": str(revision), "path": project.get("path", name)}


def git(checkout: Path, *args: str) -> str:
    try:
        result = subprocess.run(["git", "-C", str(checkout), *args], capture_output=True, text=True)
    except OSError as error:
        raise Refused(f"cannot run git: {error.strerror}") from None
    if result.returncode:
        raise Refused(f"git {args[0]} failed in the MCUboot checkout: {result.stderr.strip()}")
    return result.stdout.strip()


def declared_licence(checkout: Path) -> str:
    """Apache-2.0 when the LICENSE file is the Apache License 2.0, NOASSERTION otherwise."""
    try:
        head = (checkout / "LICENSE").read_text(encoding="utf-8", errors="replace")[:400]
    except OSError:
        return "NOASSERTION"
    return "Apache-2.0" if "Apache License Version 2.0" in " ".join(head.split()) else "NOASSERTION"


def checkout_identity(checkout: Path, revision: str) -> dict:
    """The commit, version and declared licence of a clean checkout at the pinned revision."""
    if not checkout.is_dir():
        raise Refused("the MCUboot checkout is missing. Enable the crux-boot group and run west update")
    head = git(checkout, "rev-parse", "--verify", "HEAD")
    pinned = git(checkout, "rev-parse", "--verify", f"{revision}^{{commit}}")
    if head != pinned:
        raise Refused(f"the MCUboot checkout is at {head}, not at the pin {pinned}. Run west update "
                      "and build again")
    status = git(checkout, "status", "--porcelain=v1", "--untracked-files=all", "--", ".",
                 ":(exclude)**/.DS_Store", ":(exclude).DS_Store")
    if status:
        raise Refused("the MCUboot checkout is not clean, so the image may hold changes that the "
                      "pin does not. Build from a clean checkout")
    tags = git(checkout, "tag", "--points-at", head).split()
    releases = sorted(match.group(1) for match in map(RELEASE_TAG.fullmatch, tags) if match)
    return {"commit": head, "version": releases[0] if releases else head,
            "licence": declared_licence(checkout)}


def image_facts(build_dir: Path) -> dict:
    """The SHA-256 of the MCUboot image of a sysbuild build folder."""
    image = build_dir / "mcuboot/zephyr/zephyr.bin"
    config = build_dir / "mcuboot/zephyr/.config"
    if not image.is_file() or image.stat().st_size == 0:
        raise Refused("no MCUboot image mcuboot/zephyr/zephyr.bin in the build folder, or it is "
                      "empty. Build with sysbuild and SB_CONFIG_BOOTLOADER_MCUBOOT=y")
    try:
        lines = config.read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeDecodeError):
        lines = []
    if "CONFIG_MCUBOOT=y" not in lines:
        raise Refused("mcuboot/zephyr/.config does not set CONFIG_MCUBOOT=y, so the image is not "
                      "the MCUboot image. Pass the sysbuild build folder")
    return {"file_name": image.name, "sha256": sha256_file(image)}


def created_timestamp(environ) -> str:
    value = environ.get("SOURCE_DATE_EPOCH")
    if value is None:
        moment = datetime.now(timezone.utc)
    elif re.fullmatch(r"[0-9]+", value):
        moment = datetime.fromtimestamp(int(value), timezone.utc)
    else:
        raise UsageError(f"SOURCE_DATE_EPOCH is not a whole number of seconds: {value!r}")
    return moment.strftime("%Y-%m-%dT%H:%M:%SZ")


def source_location(url: str, commit: str) -> str:
    if re.match(r"(?:https?|ssh)://", url):
        return f"git+{url}@{commit}"
    return "NOASSERTION"


def document_body(image: dict, source: dict, project: dict, supplier: str,
                  created: str) -> tuple[list, list]:
    """The lines of the document after the namespace line, and the notes on unknown fields."""
    notes = []
    github = GITHUB.fullmatch(project["url"])
    if github:
        owner, repository = github.group(1).lower(), github.group(2).lower()
        source_supplier = f"Organization: {owner}"
        source_refs = [f"PACKAGE-MANAGER purl pkg:github/{owner}/{repository}@{source['commit']}"]
    else:
        source_supplier = "NOASSERTION"
        source_refs = []
        notes.append("the MCUboot URL is not on github.com: its supplier and purl are unknown")
    if source["licence"] == "NOASSERTION":
        notes.append("the MCUboot LICENSE file is not the Apache License 2.0: licence NOASSERTION")
    if source["version"] == source["commit"]:
        notes.append("no vX.Y.Z tag on the pinned MCUboot commit: the version is the commit")
    version = source["version"]
    image_purl = f"pkg:generic/mcuboot-image@{version}?checksum=sha256:{image['sha256']}"
    lines = [
        f"Creator: {CREATOR}",
        f"Created: {created}",
        "DocumentComment: <text>The MCUboot image of one sysbuild build and the MCUboot source "
        "that the west manifest pins. The files compiled into the image are in the documents "
        "that west spdx writes for the mcuboot build folder.</text>",
        "",
        "Relationship: SPDXRef-DOCUMENT DESCRIBES SPDXRef-mcuboot-image",
        "",
        "##### Package: mcuboot-image",
        "",
        "PackageName: mcuboot-image",
        "SPDXID: SPDXRef-mcuboot-image",
        f"PackageVersion: {version}",
        f"PackageFileName: {image['file_name']}",
        f"PackageSupplier: {supplier}",
        "PackageDownloadLocation: NOASSERTION",
        "FilesAnalyzed: false",
        f"PackageChecksum: SHA256: {image['sha256']}",
        "PackageLicenseConcluded: NOASSERTION",
        "PackageLicenseDeclared: NOASSERTION",
        "PackageCopyrightText: NOASSERTION",
        "PrimaryPackagePurpose: FIRMWARE",
        f"ExternalRef: PACKAGE-MANAGER purl {image_purl}",
        "",
        f"##### Package: {project['name']}",
        "",
        f"PackageName: {project['name']}",
        "SPDXID: SPDXRef-mcuboot",
        f"PackageVersion: {version}",
        f"PackageSupplier: {source_supplier}",
        f"PackageDownloadLocation: {source_location(project['url'], source['commit'])}",
        "FilesAnalyzed: false",
        "PackageLicenseConcluded: NOASSERTION",
        f"PackageLicenseDeclared: {source['licence']}",
        "PackageCopyrightText: NOASSERTION",
        "PrimaryPackagePurpose: SOURCE",
        *[f"ExternalRef: {reference}" for reference in source_refs],
        "",
        "Relationship: SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot",
    ]
    return lines, notes


def render(body: list, prefix: str) -> str:
    """The whole document. The namespace is a version 5 UUID of the body, as SPDX 2.3 clause 6.5 allows."""
    text = "\n".join(body) + "\n"
    name = uuid.uuid5(uuid.NAMESPACE_URL, text)
    header = [
        "SPDXVersion: SPDX-2.3",
        "DataLicense: CC0-1.0",
        "SPDXID: SPDXRef-DOCUMENT",
        "DocumentName: mcuboot-image",
        f"DocumentNamespace: {prefix.rstrip('/')}/mcuboot-image-{name}",
    ]
    return "\n".join(header) + "\n" + text


def check_output(path: Path) -> None:
    if path.is_dir():
        raise UsageError(f"--output names the folder {path.name}: name the .spdx file to write")
    found = [name for name in WEST_SPDX_DOCUMENTS if (path.parent / name).exists()]
    if found:
        raise UsageError(f"the output folder holds {', '.join(found)} of west spdx, and "
                         "check-spdx-output.py refuses any other file there. Write to another folder")


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build-dir", required=True, type=Path, help="the sysbuild build folder")
    parser.add_argument("--manifest", required=True, type=Path,
                        help="the west manifest that pins MCUboot: the frozen manifest of a release, "
                             "or Crux's west.yml")
    parser.add_argument("--workspace", required=True, type=Path,
                        help="the west workspace folder that holds the MCUboot checkout")
    parser.add_argument("--supplier", required=True,
                        help='the supplier of the image, as SPDX writes it: "Organization: <name>" '
                             'or "Person: <name>"')
    parser.add_argument("--output", required=True, type=Path, help="the .spdx file to write")
    parser.add_argument("--project", default="mcuboot", help="the west project name of MCUboot")
    parser.add_argument("--namespace-prefix", default="https://spdx.org/spdxdocs",
                        help="the start of the document namespace URI, as west spdx -n")
    args = parser.parse_args(argv)
    try:
        if not SUPPLIER.fullmatch(args.supplier):
            raise UsageError('--supplier must start with "Organization: " or "Person: "')
        if not re.match(r"[a-z][a-z0-9+.-]*://[^#\s]+$", args.namespace_prefix):
            raise UsageError("--namespace-prefix must be an absolute URI without a fragment")
        created = created_timestamp(os.environ)
        check_output(args.output)
        image = image_facts(args.build_dir)
        project = manifest_project(args.manifest, args.project)
        source = checkout_identity(args.workspace / project["path"], project["revision"])
        body, notes = document_body(image, source, project, args.supplier, created)
        text = render(body, args.namespace_prefix)
    except UsageError as error:
        print(f"write-mcuboot-spdx: {error}. See {GUIDE}.", file=sys.stderr)
        return 2
    except Refused as error:
        print(f"write-mcuboot-spdx: refused: {error}. See {GUIDE}.", file=sys.stderr)
        return 1
    for note in notes:
        print(f"write-mcuboot-spdx: note: {note}", file=sys.stderr)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.output.with_name(args.output.name + ".tmp")
    temporary.write_text(text, encoding="utf-8")
    temporary.replace(args.output)
    print(f"MCUboot image SBOM: {args.output.name}, image SHA-256 {image['sha256']}, "
          f"MCUboot {source['version']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
