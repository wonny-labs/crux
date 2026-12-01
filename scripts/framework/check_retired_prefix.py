#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Fail when a file of the repository uses a retired framework name (boundary check B-4).

The framework came from crux-controller with the prefix crux_fwk_. In Crux every framework name
uses the area word framework (or app for the application interface), internal names included, so
any old spelling is a leftover or a product that reaches the old names: crux_fwk..., CRUX_FWK...,
crux-fwk..., crux::fwk and the header path crux/fwk/.

Read: every tracked and every untracked, not ignored, text file of the whole repository. Left out:
the retained records (docs/evidence/, docs/history/, docs/framework/findings/,
docs/framework/history/, docs/framework/changelog.md, any CHANGELOG.md), the rename tool that maps
the old names (scripts/framework/migrate_names.py, rename-map.tsv, its test and fixtures), this
check and its test, and ADR-0032 and its test, which name the retired prefix on purpose.

Usage: python3 scripts/framework/check_retired_prefix.py [--repo DIR]
Exit status: 0 no old name, 1 findings, 2 the check could not run.
"""

import argparse
import os
import re
import subprocess
import sys

# CONFIG_ is the one word prefix that may come before an old name (a Kconfig symbol in C, CMake or .conf).
OLD = re.compile(r"(?:(?<![A-Za-z0-9_])|(?<=CONFIG_))(?:crux_fwk\w*|CRUX_FWK\w*|crux-fwk[\w-]*|crux::fwk\w*|crux/fwk/)")

LEFT_OUT = (
    "docs/evidence/",
    "docs/history/",
    "docs/framework/findings/",
    "docs/framework/history/",
    "docs/framework/changelog.md",
    "scripts/framework/migrate_names.py",
    "scripts/framework/rename-map.tsv",
    "tests/framework/tooling/test_migrate_names.py",
    "tests/framework/tooling/fixtures/migrate_names/",
    "scripts/framework/check_retired_prefix.py",
    "tests/framework/tooling/test_check_retired_prefix.py",
    # ADR-0032 is accepted and not rewritten: check B-4 names the retired prefix there, and the
    # record's test checks that the record keeps no such prefix.
    "docs/decisions/0032-one-repository-for-crux-and-its-framework.md",
    "tests/build/test_decision_records.py",
)


def tokens(text):
    """The old framework names in text, in order."""
    return OLD.findall(text)


def left_out(name):
    return name.startswith(LEFT_OUT) or os.path.basename(name) == "CHANGELOG.md"


def list_files(repo):
    output = subprocess.run(
        ["git", "-C", str(repo), "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
        check=True, capture_output=True,
    ).stdout
    names = sorted({n for n in output.decode("utf-8", errors="surrogateescape").split("\0") if n})
    return [n for n in names if os.path.isfile(os.path.join(repo, n)) and not os.path.islink(os.path.join(repo, n))]


def check(repo):
    findings = []
    for name in list_files(repo):
        if left_out(name):
            continue
        with open(os.path.join(repo, name), "rb") as handle:
            data = handle.read()
        if b"\0" in data:
            continue
        text = data.decode("utf-8", errors="replace")
        if not OLD.search(text):
            continue
        for number, line in enumerate(text.splitlines(), 1):
            findings.extend(f"{name}:{number}: {token}" for token in tokens(line))
    return findings


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--repo", default=".", help="repository root (default: current directory)")
    args = parser.parse_args(argv)
    try:
        findings = check(args.repo)
    except (OSError, subprocess.CalledProcessError) as error:
        detail = getattr(error, "stderr", b"") or str(error).encode()
        if isinstance(detail, str):
            detail = detail.encode()
        print(f"check_retired_prefix: cannot list the files of {args.repo}: "
              f"{detail.decode(errors='replace').strip()}", file=sys.stderr)
        return 2
    for line in findings:
        print(line)
    if findings:
        print(f"{len(findings)} retired framework name(s): use the crux_framework_ or crux_app_ name "
              "from scripts/framework/rename-map.tsv (python3 scripts/framework/migrate_names.py DIR applies it)")
        return 1
    print("retired prefix check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
