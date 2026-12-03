#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Boundary check B-3 of ADR-0032: Core does not depend on the framework.

A file under components/ fails when it
- includes a framework header: a header of framework/include/crux/ or framework/test/include/crux/;
- uses a framework name: an identifier that contains crux_framework, crux_app (the whole word or
  followed by _), in any case, so CONFIG_CRUX_FRAMEWORK_* counts too;
- links the framework target crux::framework.

    scripts/check-core-framework-boundary.py [--root DIR]

Exit status: 0 no finding, 1 findings (one line each: file, line, reason), 2 wrong tree.
See docs/decisions/0032-one-repository-for-crux-and-its-framework.md, section "Boundary checks".
"""
import argparse
from pathlib import Path
import re
import sys

HEADER_FOLDERS = ("framework/include/crux", "framework/test/include/crux")
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
NAME = re.compile(r"(?i)\b\w*?crux_(?:framework|app)(?:_\w*)?\b")
TARGET = re.compile(r"\bcrux::framework\b")


def framework_headers(root):
    folders = [root / folder for folder in HEADER_FOLDERS]
    if not any(folder.is_dir() for folder in folders):
        return None
    return {f"crux/{path.name}" for folder in folders if folder.is_dir() for path in folder.glob("*.h")}


def findings(root):
    headers = framework_headers(root)
    if headers is None:
        raise FileNotFoundError(f"no framework headers under {root} ({', '.join(HEADER_FOLDERS)})")
    result = []
    for path in sorted((root / "components").rglob("*")):
        if not path.is_file():
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except (UnicodeDecodeError, OSError):
            continue
        name = path.relative_to(root).as_posix()
        for number, line in enumerate(text.splitlines(), start=1):
            include = INCLUDE.match(line)
            if include and include.group(1) in headers:
                result.append(f"{name}:{number}: includes the framework header {include.group(1)}")
            for target in TARGET.findall(line):
                result.append(f"{name}:{number}: links the framework target {target}")
            for match in NAME.finditer(TARGET.sub("", line)):
                result.append(f"{name}:{number}: uses the framework name {match.group(0)}")
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description="Boundary check B-3: Core does not depend on the framework.")
    parser.add_argument("--root", default=Path(__file__).resolve().parents[1], type=Path,
                        help="the repository root (default: this repository)")
    args = parser.parse_args(argv)
    try:
        problems = findings(args.root)
    except FileNotFoundError as error:
        print(f"error: {error}. See docs/ci.md#boundary-checks.", file=sys.stderr)
        return 2
    for problem in problems:
        print(problem)
    if problems:
        print(f"error: {len(problems)} framework dependencies under components/. Core may not use the framework "
              "(check B-3). See docs/ci.md#boundary-checks.", file=sys.stderr)
        return 1
    print("No file under components/ uses the framework (check B-3).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
