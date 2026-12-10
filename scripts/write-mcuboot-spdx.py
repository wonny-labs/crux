#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write the SPDX 2.3 document of the MCUboot image of a sysbuild build.

    write-mcuboot-spdx.py --build-dir <sysbuild build> --manifest <west manifest> \\
        --workspace <west workspace> --supplier "Organization: <product maker>" \\
        --output <folder>/mcuboot-image.spdx [--release]

The document is SPDX 2.3 tag-value, the form of the SPDX 2.3 output of ``west spdx``. It holds
two packages and their relationships:

* ``mcuboot-image``: the built image ``<build>/mcuboot/zephyr/zephyr.bin``, with its SHA-256, the
  supplier given by ``--supplier``, the version of the MCUboot source, and a ``pkg:generic`` purl
  that carries the SHA-256;
* ``mcuboot``: the MCUboot source at the commit that the image's build record
  ``<build>/mcuboot/zephyr/zephyr.meta`` names (Zephyr ``CONFIG_BUILD_OUTPUT_META``), with the
  version of an exact ``vX.Y.Z`` tag that the record lists for that commit (the commit itself
  otherwise), a VCS download location for an ``http(s)://`` or ``ssh://`` URL, a ``pkg:github``
  purl and the GitHub owner as supplier only when the manifest's URL is
  ``https://github.com/<owner>/<repository>``, and ``Apache-2.0`` as the declared licence when
  the ``LICENSE`` file at that commit is the Apache License 2.0;
* ``SPDXRef-DOCUMENT DESCRIBES SPDXRef-mcuboot-image`` and
  ``SPDXRef-mcuboot-image GENERATED_FROM SPDXRef-mcuboot``.

It refuses (exit 1) and writes nothing when the image is missing or empty, when the build's
``.config`` does not mark it as the MCUboot image (``CONFIG_MCUBOOT=y``), when the build record
is missing or malformed or marks the MCUboot module dirty, off the manifest or in another state,
when it lists more than one ``vX.Y.Z`` tag, when the recorded commit is not the manifest's pin,
when the manifest has no such project, or when the checkout is missing or lacks the recorded
commit. A malformed argument, a malformed ``SOURCE_DATE_EPOCH``, a build record or manifest that
is not JSON when PyYAML is missing, or an output folder that holds the SPDX 2.3 or SPDX 3.0
documents of ``west spdx`` is a usage error (exit 2): ``check-spdx-output.py`` refuses an extra
file there.

With ``--release`` it also refuses a state of Zephyr, of every other module in the record's
``modules`` list or of the workspace: a ``-dirty``, ``-off``, ``-extra`` or other suffix, the
revision ``unknown`` or another revision that is not a commit, and the workspace's ``extra`` flag.
Without it, those states are warnings on stderr, and the document comment starts with "Developer
SBOM, not a release SBOM" and lists them, so a developer document never equals a release document.
The MCUboot module is refused in any state either way. A release build script passes ``--release``.

``Created`` is ``SOURCE_DATE_EPOCH`` when it is set, so the same inputs give the same bytes; the
document namespace is a version 5 UUID of the rest of the document. The document is UTF-8 with LF
line ends and holds no absolute path. ``scripts/check-mcuboot-spdx.py`` imports ``collect`` and
``document`` to regenerate it. A supplier, project name or manifest URL with a control or line
break character is refused. Nothing is uploaded. See docs/product-composition.md#mcuboot-image.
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
RELEASE_TAG = re.compile(r"v([0-9]+\.[0-9]+\.[0-9]+)")  # ASCII digits only, unlike \d
# A revision in zephyr.meta: the commit, then the states that Zephyr's scripts/zephyr_module.py
# appends ("-dirty", "-off" and, with state propagation, "-extra").
META_REVISION = re.compile(r"([0-9a-f]{40})((?:-[a-z]+)*)")
COMMIT = re.compile(r"[0-9a-f]{40}")
META_FIX = ("set CONFIG_BUILD_OUTPUT_META=y in sysbuild/mcuboot.conf beside the application, as "
            "the template does, and build again")
GITHUB = re.compile(r"https://github\.com/([A-Za-z0-9_.-]+)/([A-Za-z0-9_.-]+?)(?:\.git)?/?")
SUPPLIER = re.compile(r"(?:Organization|Person): \S.*")
PROJECT = re.compile(r"[A-Za-z0-9][A-Za-z0-9_.-]*")
CREATOR = "Tool: crux-write-mcuboot-spdx-1"  # SPDX 2.3 clause 6.8: toolidentifier-version
NAMESPACE_PREFIX = "https://spdx.org/spdxdocs"
COMMENT = ("The MCUboot image of one sysbuild build and the MCUboot source that its build record "
           "zephyr.meta names. The files compiled into the image are in the documents that west spdx "
           "writes for the mcuboot build folder.")
DEVELOPER = "Developer SBOM, not a release SBOM: written without --release."


class Refused(Exception):
    """The inputs do not identify one MCUboot image built from the pinned source (exit 1)."""


class UsageError(Exception):
    """An argument or the environment is malformed (exit 2)."""


def one_line(text) -> str:
    return " ".join(str(text).split())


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
    except OSError as error:
        raise Refused(f"cannot read the manifest {path.name}: {one_line(error.strerror)}") from None
    except UnicodeDecodeError:
        raise Refused(f"cannot read the manifest {path.name}: not UTF-8 text") from None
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
        raise Refused(f"{path.name} is not valid YAML: {one_line(error)}") from None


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
    if not isinstance(url, str) or not url.isprintable() or " " in url or "#" in url:
        raise Refused(f"the URL of project {name} in {path.name} holds whitespace, a control or "
                      "line break character, or a fragment, so it cannot go into the document")
    return {"name": name, "url": url, "revision": str(revision), "path": project.get("path", name)}


def git(checkout: Path, *args: str) -> str:
    try:
        result = subprocess.run(["git", "-C", str(checkout), *args], capture_output=True, text=True)
    except OSError as error:
        raise Refused(f"cannot run git: {error.strerror}") from None
    if result.returncode:
        raise Refused(f"git {args[0]} failed in the MCUboot checkout: {one_line(result.stderr)}")
    return result.stdout.strip()


def build_record(build_dir: Path, project: str) -> dict:
    """The commit and tags of the MCUboot module in the image's build record zephyr.meta.

    Zephyr's scripts/zephyr_module.py --meta-out writes the record at build time with yaml.dump:
    ``modules`` is a list of ``{name, path, revision, remote, tags}``, and the revision is the
    commit followed by ``-dirty`` when the checkout had changes and ``-off`` when it was not at
    the manifest's revision of the last ``west update``.
    """
    name = "mcuboot/zephyr/zephyr.meta"
    path = build_dir / name
    try:
        text = path.read_text(encoding="utf-8")
    except FileNotFoundError:
        raise Refused(f"no build record {name}, so the built MCUboot revision is unknown: "
                      f"{META_FIX}") from None
    except OSError as error:
        raise Refused(f"cannot read {name}: {one_line(error.strerror)}") from None
    except UnicodeDecodeError:
        raise Refused(f"cannot read {name}: not UTF-8 text") from None
    try:
        import yaml  # PyYAML, which west and the Zephyr build install
    except ImportError:
        try:
            record = json.loads(text)
        except json.JSONDecodeError:
            raise UsageError(f"{name} is not JSON, and PyYAML, which reads the block YAML that "
                             "Zephyr writes, is not installed: install west or PyYAML") from None
    else:
        try:
            record = yaml.safe_load(text)
        except yaml.YAMLError as error:
            raise Refused(f"{name} is not valid YAML: {one_line(error)}") from None
    modules = record.get("modules") if isinstance(record, dict) else None
    if not isinstance(modules, list):
        raise Refused(f"{name} has no list of modules: {META_FIX}")
    found = [item for item in modules if isinstance(item, dict) and item.get("name") == project]
    if len(found) != 1:
        raise Refused(f"{name} lists no module {project} (or more than one). Pass the sysbuild "
                      "build folder of an image built with the MCUboot module")
    revision = found[0].get("revision")
    match = META_REVISION.fullmatch(revision) if isinstance(revision, str) else None
    if not match:
        raise Refused(f"{name} gives the {project} revision {one_line(revision)!r}, not a Git "
                      "commit. Build from a west workspace")
    states = [state for state in match.group(2).split("-") if state]
    if "dirty" in states:
        raise Refused(f"{name} marks {project} dirty: the image was built from a checkout with "
                      "changes. Build from a clean checkout")
    if states:
        raise Refused(f"{name} marks {project} {'-'.join(states)}: the image was built from a "
                      "checkout off the manifest. Run west update and build again")
    tags = found[0].get("tags") or []
    if not isinstance(tags, list):
        raise Refused(f"{name} gives the {project} tags in a form that is not a list")
    return {"commit": match.group(1), "tags": [str(tag) for tag in tags],
            "states": build_states(record, project)}


def revision_state(subject: str, revision) -> str | None:
    """How a revision in zephyr.meta falls short of a clean commit on the manifest, or None."""
    match = META_REVISION.fullmatch(revision) if isinstance(revision, str) else None
    if not match:
        return f"{subject} revision {'unknown' if revision == 'unknown' else 'not a commit'}"
    return f"{subject} {match.group(2)}" if match.group(2) else None


def build_states(record: dict, project: str) -> list:
    """The states of Zephyr, of every module other than the pinned one and of the workspace that a
    release build refuses, in record order. Each is fixed text and a west project name, so it can
    go into the document. The pinned module is refused in every build by build_record."""
    zephyr = record.get("zephyr")
    states = [revision_state("zephyr", zephyr.get("revision") if isinstance(zephyr, dict) else None)]
    for item in record["modules"]:
        item = item if isinstance(item, dict) else {}
        if item.get("name") == project:
            continue
        name = item.get("name")
        subject = name if isinstance(name, str) and PROJECT.fullmatch(name) else \
            "a module without a valid name"
        states.append(revision_state(subject, item.get("revision")))
    workspace = record.get("workspace")
    if isinstance(workspace, dict) and workspace.get("extra"):
        states.append("extra modules")  # ZEPHYR_EXTRA_MODULES: modules outside the west manifest
    return [state for state in states if state]


def declared_licence(checkout: Path, commit: str) -> str:
    """Apache-2.0 when LICENSE at the commit is the Apache License 2.0, NOASSERTION otherwise."""
    result = subprocess.run(["git", "-C", str(checkout), "show", f"{commit}:LICENSE"],
                            capture_output=True)
    if result.returncode:
        return "NOASSERTION"
    head = result.stdout[:400].decode("utf-8", errors="replace")
    return "Apache-2.0" if "Apache License Version 2.0" in " ".join(head.split()) else "NOASSERTION"


def source_identity(checkout: Path, revision: str, record: dict) -> dict:
    """The commit, version and declared licence of the source that the build record names.

    The commit and tags come from the build record, so a checkout that moved after the build
    does not change them. The checkout serves only to resolve a pin that is not a commit and to
    read LICENSE at the recorded commit.
    """
    if not checkout.is_dir():
        raise Refused("the MCUboot checkout is missing. Enable the crux-boot group and run west update")
    commit = record["commit"]
    pinned = revision.lower() if COMMIT.fullmatch(revision.lower()) else \
        git(checkout, "rev-parse", "--verify", f"{revision}^{{commit}}")
    if commit != pinned:
        raise Refused(f"the build record names MCUboot {commit}, not the pin {pinned}. Pass the "
                      "manifest of this build")
    present = subprocess.run(["git", "-C", str(checkout), "cat-file", "-e", f"{commit}^{{commit}}"],
                             capture_output=True)
    if present.returncode:
        raise Refused(f"the MCUboot checkout lacks the recorded commit {commit}. Run west update")
    releases = [match.group(1) for match in map(RELEASE_TAG.fullmatch, record["tags"]) if match]
    if len(releases) > 1:
        raise Refused("the build record lists more than one release tag for MCUboot ("
                      f"{', '.join('v' + release for release in releases)}), so the version is "
                      "ambiguous")
    return {"commit": commit, "version": releases[0] if releases else commit,
            "licence": declared_licence(checkout, commit)}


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


def document_comment(release: bool, states: list) -> str:
    """The document comment. A developer document says so first, with the states that --release
    refuses, so that it never equals a release document."""
    if release:
        return COMMENT
    return f"{DEVELOPER} States that --release refuses: {'; '.join(states) or 'none'}. {COMMENT}"


def document_body(image: dict, source: dict, project: dict, supplier: str,
                  created: str, comment: str) -> tuple[list, list]:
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
        notes.append("the MCUboot URL is not https://github.com/<owner>/<repository>: its supplier "
                     "and purl are unknown")
    if source["licence"] == "NOASSERTION":
        notes.append("the MCUboot LICENSE file is not the Apache License 2.0: licence NOASSERTION")
    if source["version"] == source["commit"]:
        notes.append("no vX.Y.Z tag on the pinned MCUboot commit: the version is the commit")
    version = source["version"]
    image_purl = f"pkg:generic/mcuboot-image@{version}?checksum=sha256:{image['sha256']}"
    lines = [
        f"Creator: {CREATOR}",
        f"Created: {created}",
        f"DocumentComment: <text>{comment}</text>",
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


def check_arguments(supplier: str, namespace_prefix: str, project: str) -> None:
    """Refuse an argument that would put a malformed line into the document (UsageError)."""
    # str.isprintable is false for control characters, CR, tab and every Unicode line or
    # paragraph separator, so the supplier stays on its own line for every reader.
    if not SUPPLIER.fullmatch(supplier) or not supplier.isprintable():
        raise UsageError('--supplier must start with "Organization: " or "Person: " and hold no '
                         "control or line break character")
    if not re.match(r"[a-z][a-z0-9+.-]*://[^#\s]+$", namespace_prefix) or \
            not namespace_prefix.isprintable():
        raise UsageError("--namespace-prefix must be an absolute URI without a fragment")
    if not PROJECT.fullmatch(project):
        raise UsageError("--project must be a west project name: letters, digits, '_', '.' and '-'")


def collect(build_dir: Path, manifest: Path, workspace: Path, project_name: str, *,
            release: bool) -> dict:
    """Every fact of the document except the supplier, the namespace prefix and the time.

    With release, a state of Zephyr, another module or the workspace is refused; without it, the
    states go into the facts and the document says that it is a developer SBOM.
    """
    image = image_facts(build_dir)
    record = build_record(build_dir, project_name)
    if release and record["states"]:
        raise Refused(f"zephyr.meta marks {', '.join(record['states'])}: a release SBOM needs Zephyr "
                      "and every module at a clean commit on the manifest, and no extra modules. "
                      "Build from a clean workspace after west update, or leave out --release for "
                      "a developer SBOM")
    project = manifest_project(manifest, project_name)
    source = source_identity(workspace / project["path"], project["revision"], record)
    return {"image": image, "project": project, "source": source, "release": release,
            "states": record["states"]}


def document(facts: dict, supplier: str, namespace_prefix: str, created: str) -> tuple[str, list]:
    """The document text and the notes on unknown fields. The same inputs give the same text."""
    comment = document_comment(facts["release"], facts["states"])
    body, notes = document_body(facts["image"], facts["source"], facts["project"], supplier, created,
                                comment)
    return render(body, namespace_prefix), notes


def developer_messages(facts: dict) -> list:
    """The warnings of a developer build, one per state, and the note that marks it."""
    if facts["release"]:
        return []
    return [*(f"warning: zephyr.meta marks {state}; --release refuses it" for state in facts["states"]),
            "note: developer SBOM: the document says that it is not a release SBOM. The release "
            "build passes --release"]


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
    parser.add_argument("--namespace-prefix", default=NAMESPACE_PREFIX,
                        help="the start of the document namespace URI, as west spdx -n")
    parser.add_argument("--release", action="store_true",
                        help="a release SBOM: refuse a dirty, off, extra or unknown state of Zephyr, "
                             "of any module or of the workspace in zephyr.meta. Without it, those "
                             "states are warnings and the document says that it is a developer "
                             "SBOM. The MCUboot module itself is refused in any state either way")
    args = parser.parse_args(argv)
    try:
        check_arguments(args.supplier, args.namespace_prefix, args.project)
        created = created_timestamp(os.environ)
        check_output(args.output)
        facts = collect(args.build_dir, args.manifest, args.workspace, args.project,
                        release=args.release)
        text, notes = document(facts, args.supplier, args.namespace_prefix, created)
        image, source = facts["image"], facts["source"]
    except UsageError as error:
        print(f"write-mcuboot-spdx: {error}. See {GUIDE}.", file=sys.stderr)
        return 2
    except Refused as error:
        print(f"write-mcuboot-spdx: refused: {error}. See {GUIDE}.", file=sys.stderr)
        return 1
    for note in notes:
        print(f"write-mcuboot-spdx: note: {note}", file=sys.stderr)
    for message in developer_messages(facts):
        print(f"write-mcuboot-spdx: {message}", file=sys.stderr)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.output.with_name(args.output.name + ".tmp")
    temporary.write_bytes(text.encode("utf-8"))  # LF on every host, so the check can compare bytes
    temporary.replace(args.output)
    print(f"MCUboot image SBOM: {args.output.name}, image SHA-256 {image['sha256']}, "
          f"MCUboot {source['version']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
