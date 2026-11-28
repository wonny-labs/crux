#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Helpers of scripts/ci/jenkins/sonar.sh (docs/ci.md#sonarcloud).

    sonar_tools.py compile-db --root REPO --out FILE DB [DB ...]
        Write one compilation database with the entries of the given ones whose source file is
        inside REPO and outside REPO/build. When several entries name one file, the first wins,
        so list the databases in order of preference. SonarCloud analyses only the files that
        the database names, so this sets which first-party files are analysed.

    sonar_tools.py unpack ZIP DEST
        Unpack a zip archive into DEST and keep the Unix file modes it records, which Python's
        zipfile drops. The scanner and its Java runtime need their executable bits. An entry
        that would land outside DEST stops the unpacking.

Exit status: 0 done, 1 a failure that the message names, 2 a usage error.
"""
import argparse
import json
from pathlib import Path
import sys
import zipfile

DOC = "docs/ci.md#sonarcloud"


def entry_file(entry):
    path = Path(entry["file"])
    if not path.is_absolute():
        path = Path(entry["directory"]) / path
    return path.resolve()


def compile_db(root, out, databases):
    root = Path(root).resolve()
    build = root / "build"
    kept, seen = [], set()
    for database in databases:
        try:
            entries = json.loads(Path(database).read_text())
        except (OSError, ValueError) as error:
            print(f"error: cannot read the compilation database {database}: {error}. "
                  f"Check that the coverage build ran. See {DOC}.", file=sys.stderr)
            return 1
        for entry in entries:
            path = entry_file(entry)
            if root not in path.parents or build == path or build in path.parents:
                continue
            if path in seen:
                continue
            seen.add(path)
            kept.append(entry)
    if not kept:
        print(f"error: the compilation databases name no file of the repository. "
              f"Check that the coverage build compiled the components. See {DOC}.", file=sys.stderr)
        return 1
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_text(json.dumps(kept, indent=2) + "\n")
    print(f"compilation database: {len(kept)} first-party entries in {out}")
    return 0


def unpack(archive, dest):
    dest = Path(dest).resolve()
    with zipfile.ZipFile(archive) as zip_file:
        for info in zip_file.infolist():
            target = (dest / info.filename).resolve()
            if target != dest and dest not in target.parents:
                print(f"error: {archive} holds {info.filename}, which lands outside {dest}. "
                      f"Download the archive again. See {DOC}.", file=sys.stderr)
                return 1
        for info in zip_file.infolist():
            path = Path(zip_file.extract(info, dest))
            mode = (info.external_attr >> 16) & 0o777
            if mode and not info.is_dir():
                path.chmod(mode)
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    db = commands.add_parser("compile-db")
    db.add_argument("--root", required=True)
    db.add_argument("--out", required=True)
    db.add_argument("databases", nargs="+")
    archive = commands.add_parser("unpack")
    archive.add_argument("archive")
    archive.add_argument("dest")
    args = parser.parse_args(argv)
    if args.command == "compile-db":
        return compile_db(args.root, args.out, args.databases)
    return unpack(args.archive, args.dest)


if __name__ == "__main__":
    sys.exit(main())
