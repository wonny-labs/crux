#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Refuse a release build whose source trees are not clean.

Usage:
    check-release-clean-tree.py --workspace <west workspace> [options]
    check-release-clean-tree.py --project <path> [--project <path> ...] [options]

Options:
    --build-dir <dir>      a Zephyr build folder, after CMake has run (repeatable). Every module in
                           its zephyr_modules.txt must lie in a checked project, and ignored files
                           inside the folder are allowed.
    --allow-ignored <glob> allow ignored files that match <glob> (repeatable). The pattern is
                           matched against the path inside the project and against every tail of
                           it that starts after a "/"; "*" also matches "/". Example: __pycache__/*

The projects are every project that `west list` prints for the workspace, the manifest repository
included, or the paths given with --project. For each project the check refuses, with one line per
cause:

- a path that is missing, is not a Git work tree, is not the top of one, or has no commit;
- tracked files that are modified, staged or deleted, and untracked files, as
  `git status --porcelain=v1 --untracked-files=all` lists them;
- ignored files (`--ignored`), unless they lie in a --build-dir folder or match --allow-ignored;
- submodule entries, which this check does not inspect;
- files marked assume-unchanged or skip-worktree, whose changes git status does not show.

It also refuses ZEPHYR_MODULES, ZEPHYR_EXTRA_MODULES or EXTRA_ZEPHYR_MODULES in the environment,
because Zephyr then adds modules that the west manifest does not pin.

Git runs without the caller's GIT_* variables and with core.fsmonitor off, so neither can point the
check at another repository or answer from a stale cache, and with --no-optional-locks, so that
git status does not rewrite the index. The check only reads; it needs no network.
It does not compare a project's commit with the manifest; the build record and `west crux-pins` do.

Exit status: 0 every tree is clean, 1 refused, 2 usage error (bad arguments, no git, no west).
See docs/product-release.md#clean-tree-check.
"""

from __future__ import annotations

import argparse
import fnmatch
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

GUIDE = "docs/product-release.md#clean-tree-check"
MODULE_VARIABLES = ("ZEPHYR_MODULES", "ZEPHYR_EXTRA_MODULES", "EXTRA_ZEPHYR_MODULES")
MODULE_LINE = re.compile(r'"([^"]*)":"([^"]*)":"([^"]*)"')  # Zephyr scripts/zephyr_module.py --cmake-out
SHOWN_PATHS = 5


class UsageError(Exception):
    """An argument or the environment is unusable (exit 2)."""


def summary(count: int, what: str, paths: list[str]) -> str:
    shown = ", ".join(paths[:SHOWN_PATHS]) + (", ..." if len(paths) > SHOWN_PATHS else "")
    return f"{count} {what}: {shown}"


class Git:
    def __init__(self) -> None:
        executable = shutil.which("git")
        if not executable:
            raise UsageError("git not found. Install Git")
        self.executable = executable
        self.env = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}

    def run(self, path: Path, *args: str) -> subprocess.CompletedProcess:
        try:
            return subprocess.run([self.executable, "--no-optional-locks", "-c", "core.fsmonitor=false",
                                   "-C", str(path), *args], capture_output=True, env=self.env)
        except OSError as error:
            raise UsageError(f"cannot run git: {error.strerror}") from None

    def top(self, path: Path) -> str | None:
        result = self.run(path, "rev-parse", "--show-toplevel")
        if result.returncode:
            return None
        return os.path.realpath(os.fsdecode(result.stdout).strip())


def records(output: bytes) -> list[str]:
    return [os.fsdecode(record) for record in output.split(b"\0") if record]


def allowed_ignored(project: str, relative: str, build_dirs: list[str], patterns: list[str]) -> bool:
    absolute = os.path.realpath(os.path.join(project, relative))
    if any(absolute == folder or absolute.startswith(folder + os.sep) for folder in build_dirs):
        return True
    tails = [relative] + [relative[index + 1:] for index, char in enumerate(relative)
                          if char == "/" and index + 1 < len(relative)]
    return any(fnmatch.fnmatchcase(tail, pattern) for tail in tails for pattern in patterns)


def check_project(git: Git, display: str, path: Path, build_dirs: list[str],
                  patterns: list[str]) -> list[str]:
    if not path.is_dir():
        return [f"{display}: missing, or not a folder"]
    real = os.path.realpath(path)
    top = git.top(path)
    if top is None:
        return [f"{display}: not a Git work tree"]
    if top != real:
        return [f"{display}: not the top of a Git work tree (its top is {top})"]
    if git.run(path, "rev-parse", "--verify", "--quiet", "HEAD^{commit}").returncode:
        return [f"{display}: no commit checked out"]

    status = git.run(path, "status", "--porcelain=v1", "-z", "--untracked-files=all",
                     "--ignored=traditional", "--ignore-submodules=none")
    if status.returncode:
        return [f"{display}: git status failed: {' '.join(os.fsdecode(status.stderr).split())}"]
    changed, untracked, ignored = [], [], []
    entries = records(status.stdout)
    index = 0
    while index < len(entries):
        code, relative = entries[index][:2], entries[index][3:]
        if code == "??":
            untracked.append(relative)
        elif code == "!!":
            if not allowed_ignored(real, relative, build_dirs, patterns):
                ignored.append(relative)
        else:
            changed.append(relative)
            if "R" in code or "C" in code:
                index += 1  # the next record is the source path of the rename or copy
        index += 1

    stage = records(git.run(path, "ls-files", "--stage", "-z").stdout)
    submodules = [entry.split("\t", 1)[1] for entry in stage if entry.startswith("160000 ")]
    tagged = records(git.run(path, "ls-files", "-v", "-z").stdout)
    hidden = [entry[2:] for entry in tagged if entry[0].islower() or entry[0] == "S"]

    causes = []
    for paths, what in ((changed, "tracked files modified, staged or deleted"),
                        (untracked, "untracked files"),
                        (ignored, "ignored files"),
                        (submodules, "submodule entries, which this check does not inspect"),
                        (hidden, "files marked assume-unchanged or skip-worktree, "
                                 "so git status does not show their changes")):
        if paths:
            causes.append(f"{display}: {summary(len(paths), what, paths)}")
    return causes


def west_projects(workspace: Path) -> list[tuple[str, Path]]:
    if not (workspace / ".west").is_dir():
        raise UsageError(f"{workspace} has no .west folder. Give the top folder of the west workspace")
    west = shutil.which("west")
    if not west:
        raise UsageError("west not found. Install west, or give the projects with --project")
    try:
        result = subprocess.run([west, "list", "--format={name}\t{path}"], cwd=workspace,
                                capture_output=True, text=True)
    except OSError as error:
        raise UsageError(f"cannot run west: {error.strerror}") from None
    if result.returncode:
        raise UsageError(f"west list failed: {' '.join(result.stderr.split())}")
    projects = []
    for line in result.stdout.splitlines():
        if not line.strip():
            continue
        name, separator, relative = line.partition("\t")
        if not separator or not relative:
            raise UsageError(f"west list printed an unexpected line: {line!r}")
        projects.append((relative, workspace / relative))
    return projects


def build_modules(build_dir: Path) -> tuple[list[tuple[str, Path]], list[str]]:
    listing = build_dir / "zephyr_modules.txt"
    try:
        text = listing.read_text(encoding="utf-8")
    except FileNotFoundError:
        return [], [f"{build_dir}: no zephyr_modules.txt, so the modules of the build are unknown. "
                    "Give a Zephyr build folder after CMake has run"]
    except (OSError, UnicodeDecodeError) as error:
        return [], [f"cannot read {listing}: {error}"]
    modules, causes = [], []
    for number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        match = MODULE_LINE.fullmatch(line.strip())
        if not match:
            causes.append(f'{listing} line {number}: not of the form "name":"path":"cmake path"')
            continue
        modules.append((match.group(1), Path(match.group(2))))
    return modules, causes


def check(args: argparse.Namespace) -> tuple[list[str], str]:
    git = Git()
    causes = [f"the environment sets {name}, which adds Zephyr modules that the west manifest "
              "does not pin. Unset it for the release build"
              for name in MODULE_VARIABLES if os.environ.get(name)]

    if args.workspace is not None:
        projects = west_projects(args.workspace)
    else:
        projects = [(str(path), path) for path in args.project]
    if not projects:
        return causes + ["no project to check: west list printed none"], ""

    build_dirs = [os.path.realpath(folder) for folder in args.build_dir]
    seen, tops = set(), set()
    for display, path in projects:
        real = os.path.realpath(path)
        if real in seen:
            continue
        seen.add(real)
        tops.add(real)
        causes += check_project(git, display, path, build_dirs, args.allow_ignored)

    module_count = 0
    for folder in args.build_dir:
        modules, problems = build_modules(folder)
        causes += problems
        for name, module in modules:
            module_count += 1
            if not module.is_dir():
                causes.append(f"module {name}: {module} does not exist")
                continue
            top = git.top(module)
            if top is None:
                causes.append(f"module {name} at {module}: not a Git work tree")
            elif top not in tops:
                causes.append(f"module {name} at {module}: not in a checked project, so the "
                              "west manifest does not pin it")
    count = len(seen)
    done = f"OK: {count} project{'s' if count != 1 else ''} clean"
    if args.build_dir:
        done += f"; {module_count} modules, all inside them"
    return causes, done


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--workspace", type=Path, help="top folder of the west workspace")
    source.add_argument("--project", type=Path, action="append",
                        help="a project's Git work tree (repeatable)")
    parser.add_argument("--build-dir", type=Path, action="append", default=[],
                        help="a Zephyr build folder after CMake has run (repeatable)")
    parser.add_argument("--allow-ignored", action="append", default=[], metavar="GLOB",
                        help="allow ignored files that match GLOB (repeatable)")
    args = parser.parse_args(argv)
    try:
        causes, done = check(args)
    except UsageError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    if causes:
        for cause in causes:
            print(f"error: {cause}", file=sys.stderr)
        print(f"A release build needs clean source trees. See {GUIDE}.", file=sys.stderr)
        return 1
    print(done)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
