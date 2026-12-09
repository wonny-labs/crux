#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Refuse a release build whose source trees are not clean.

Usage:
    check-release-clean-tree.py --workspace <west workspace> [options]
    check-release-clean-tree.py --project <path> [--project <path> ...] [options]

Options:
    --build-dir <dir>      a Zephyr build folder after CMake has run (repeatable): it must hold
                           CMakeCache.txt and zephyr_modules.txt and must not hold a checked
                           project. Ignored files inside it are allowed.
    --allow-ignored <glob> allow ignored files whose path inside the project matches <glob>
                           (repeatable). The pattern starts at the project root, and "*" also
                           matches "/". Example: '*/__pycache__/*'. A pattern made only of "*",
                           "?" and "/" is refused.

The projects are every project that `west list` prints for the workspace, the manifest repository
included, or the paths given with --project. For each project the check refuses, with one line per
cause:

- a path that is missing, is not a Git work tree, is not the top of one, or has no commit;
- tracked files that are modified, staged or deleted, and untracked files, as
  `git status --porcelain=v1 --untracked-files=all` lists them;
- ignored files (`--ignored`), unless they lie in a --build-dir folder or match --allow-ignored;
- a submodule whose folder holds files, because this check does not look inside it. A submodule
  that is not checked out (an empty folder, as west leaves it) passes;
- files marked assume-unchanged or skip-worktree, whose changes git status does not show;
- a failing git status or git ls-files.

It also refuses ZEPHYR_MODULES, ZEPHYR_EXTRA_MODULES or EXTRA_ZEPHYR_MODULES in the environment,
because Zephyr then adds modules that the west manifest does not pin. For each --build-dir it
refuses a module in zephyr_modules.txt, and ZEPHYR_BASE, APPLICATION_SOURCE_DIR or APP_DIR in
CMakeCache.txt, that lies outside every checked project or inside a build folder.

Limits: a module that -DZEPHYR_EXTRA_MODULES adds from inside a checked project passes, because
that project's commit pins its files. The check does not read the dirty, extra and off states of
zephyr.meta, and does not compare a project's commit with the manifest. Git settings in the
global or system configuration, such as core.fileMode=false, core.autocrlf or clean filters, can
hide a difference; the check keeps them, so that safe.directory still works in a container.

Git runs without the caller's GIT_* variables, with core.fsmonitor off and with
--no-optional-locks, so that no variable points it at another repository, no cache answers for
it and git status does not rewrite the index. The check only reads; it needs no network.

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
CACHE_LINE = re.compile(r"([A-Za-z0-9_.+-]+):[A-Z]+=(.*)")
CACHE_SOURCES = ("ZEPHYR_BASE", "APPLICATION_SOURCE_DIR")  # required; APP_DIR is checked if present
SHOWN_PATHS = 5


class UsageError(Exception):
    """An argument or the environment is unusable (exit 2)."""


def printable(text: str) -> str:
    """Keep one cause on one line: escape newlines, control characters and undecodable bytes."""
    return "".join(char if char.isprintable() else repr(char)[1:-1] for char in text)


def summary(count: int, what: str, paths: list[str]) -> str:
    shown = ", ".join(printable(path) for path in paths[:SHOWN_PATHS])
    return f"{count} {what}: {shown}" + (", ..." if len(paths) > SHOWN_PATHS else "")


def inside(path: str, folder: str) -> bool:
    return path == folder or path.startswith(folder.rstrip(os.sep) + os.sep)


def check_pattern(pattern: str) -> str:
    if not pattern.strip("*?/"):
        raise UsageError(f"--allow-ignored {pattern!r} would allow every ignored file. "
                         "Name the files, for example '*/__pycache__/*'")
    return pattern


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

    def top(self, path: Path) -> tuple[str | None, str]:
        """The real path of the work tree's top, or None and Git's first error line."""
        result = self.run(path, "rev-parse", "--show-toplevel")
        if result.returncode:
            lines = os.fsdecode(result.stderr).strip().splitlines()
            return None, lines[0] if lines else "git rev-parse failed"
        return os.path.realpath(os.fsdecode(result.stdout).strip()), ""


def records(output: bytes) -> list[str]:
    return [os.fsdecode(record) for record in output.split(b"\0") if record]


class Checker:
    def __init__(self, args: argparse.Namespace) -> None:
        self.git = Git()
        self.workspace = os.path.realpath(args.workspace) if args.workspace is not None else None
        self.patterns = [check_pattern(pattern) for pattern in args.allow_ignored]
        self.build_args = args.build_dir
        self.build_dirs = [os.path.realpath(folder) for folder in args.build_dir]
        self.tops: set[str] = set()

    def show(self, path) -> str:
        """A path for a message: relative to the workspace when it lies inside it."""
        real = os.path.realpath(path)
        if self.workspace and inside(real, self.workspace):
            return printable(os.path.relpath(real, self.workspace))
        return printable(str(path))

    def git_reason(self, reason: str, path) -> str:
        for spelling in {str(path), os.path.realpath(path)}:
            reason = reason.replace(spelling, self.show(path))
        return printable(reason)

    def allowed_ignored(self, project: str, relative: str) -> bool:
        # normpath, not realpath: a link that points into a build folder is not inside it.
        absolute = os.path.normpath(os.path.join(project, relative))
        if any(inside(absolute, folder) for folder in self.build_dirs):
            return True
        return any(fnmatch.fnmatchcase(relative, pattern) for pattern in self.patterns)

    def project(self, display: str, path: Path) -> list[str]:
        display = printable(display)
        if not path.is_dir():
            return [f"{display}: missing, or not a folder"]
        real = os.path.realpath(path)
        top, reason = self.git.top(path)
        if top is None:
            return [f"{display}: not a Git work tree ({self.git_reason(reason, path)})"]
        if top != real:
            return [f"{display}: not the top of a Git work tree (its top is {self.show(top)})"]
        if self.git.run(path, "rev-parse", "--verify", "--quiet", "HEAD^{commit}").returncode:
            return [f"{display}: no commit checked out"]

        causes = []
        status = self.git.run(path, "status", "--porcelain=v1", "-z", "--untracked-files=all",
                              "--ignored=traditional", "--ignore-submodules=none")
        stage = self.git.run(path, "ls-files", "--stage", "-z")
        tagged = self.git.run(path, "ls-files", "-v", "-z")
        for result, name in ((status, "git status"), (stage, "git ls-files --stage"),
                             (tagged, "git ls-files -v")):
            if result.returncode:
                first = (os.fsdecode(result.stderr).strip().splitlines() or ["no message"])[0]
                causes.append(f"{display}: {name} failed: {self.git_reason(first, path)}")
        if causes:
            return causes

        changed, untracked, ignored = [], [], []
        entries = records(status.stdout)
        index = 0
        while index < len(entries):
            code, relative = entries[index][:2], entries[index][3:]
            if code == "??":
                untracked.append(relative)
            elif code == "!!":
                if not self.allowed_ignored(real, relative):
                    ignored.append(relative)
            else:
                changed.append(relative)
                if "R" in code or "C" in code:
                    index += 1  # the next record is the source path of the rename or copy
            index += 1

        gitlinks = [entry.split("\t", 1)[1] for entry in records(stage.stdout)
                    if entry.startswith("160000 ")]
        populated = [link for link in gitlinks
                     if (path / link).is_dir() and any((path / link).iterdir())]
        hidden = [entry[2:] for entry in records(tagged.stdout)
                  if entry[0].islower() or entry[0] == "S"]

        for paths, what in ((changed, "tracked files modified, staged or deleted"),
                            (untracked, "untracked files"),
                            (ignored, "ignored files"),
                            (populated, "checked-out submodules, which this check does not inspect"),
                            (hidden, "files marked assume-unchanged or skip-worktree, "
                                     "so git status does not show their changes")):
            if paths:
                causes.append(f"{display}: {summary(len(paths), what, paths)}")
        return causes

    def source(self, label: str, path: Path) -> list[str]:
        """A module or cached source folder of a build must lie in a checked project."""
        if not path.is_dir():
            return [f"{label}: {self.show(path)} does not exist"]
        real = os.path.realpath(path)
        if any(inside(real, folder) for folder in self.build_dirs):
            return [f"{label} at {self.show(path)}: inside a build folder, so no project pins it"]
        top, reason = self.git.top(path)
        if top is None:
            return [f"{label} at {self.show(path)}: not a Git work tree "
                    f"({self.git_reason(reason, path)})"]
        if top not in self.tops:
            return [f"{label} at {self.show(path)}: not in a checked project, so the west "
                    "manifest does not pin it"]
        return []

    def build(self, folder: Path, real: str) -> tuple[list[str], int]:
        shown = printable(str(folder))
        if any(inside(top, real) for top in self.tops):
            return [f"{shown}: holds a checked project, so it cannot be a build folder"], 0
        causes, modules = [], 0
        cache = folder / "CMakeCache.txt"
        try:
            values = {}
            for line in cache.read_text(encoding="utf-8").splitlines():
                match = CACHE_LINE.fullmatch(line)
                if match:
                    values[match.group(1)] = match.group(2)
        except FileNotFoundError:
            values = None
            causes.append(f"{shown}: no CMakeCache.txt. Give a Zephyr build folder after CMake has run")
        except (OSError, UnicodeDecodeError) as error:
            values = None
            causes.append(f"{shown}: cannot read CMakeCache.txt: {printable(str(error))}")
        if values is not None:
            for key in CACHE_SOURCES + ("APP_DIR",):
                if values.get(key):
                    causes += self.source(f"{key} of {shown}", Path(values[key]))
                elif key in CACHE_SOURCES:
                    causes.append(f"{shown}: CMakeCache.txt has no {key}")

        listing = folder / "zephyr_modules.txt"
        try:
            text = listing.read_text(encoding="utf-8")
        except FileNotFoundError:
            return causes + [f"{shown}: no zephyr_modules.txt, so the modules of the build are "
                             "unknown. Give a Zephyr build folder after CMake has run"], 0
        except (OSError, UnicodeDecodeError) as error:
            return causes + [f"{shown}: cannot read zephyr_modules.txt: {printable(str(error))}"], 0
        for number, line in enumerate(text.splitlines(), start=1):
            if not line.strip():
                continue
            match = MODULE_LINE.fullmatch(line.strip())
            if not match:
                causes.append(f'{shown}/zephyr_modules.txt line {number}: not of the form '
                              '"name":"path":"cmake path"')
                continue
            modules += 1
            causes += self.source(f"module {printable(match.group(1))}", Path(match.group(2)))
        return causes, modules

    def run(self, projects: list[tuple[str, Path]]) -> tuple[list[str], str]:
        causes = [f"the environment sets {name}, which adds Zephyr modules that the west manifest "
                  "does not pin. Unset it for the release build"
                  for name in MODULE_VARIABLES if os.environ.get(name)]
        if not projects:
            return causes + ["no project to check: west list printed none"], ""
        checked = []
        for display, path in projects:
            real = os.path.realpath(path)
            if real not in self.tops:
                self.tops.add(real)
                checked.append((display, path))
        for display, path in checked:
            causes += self.project(display, path)
        modules = 0
        for folder, real in zip(self.build_args, self.build_dirs):
            problems, count = self.build(folder, real)
            causes += problems
            modules += count
        done = f"OK: {len(checked)} project{'s' if len(checked) != 1 else ''} clean"
        if self.build_args:
            done += f"; {modules} modules and the build sources, all inside them"
        return causes, done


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


def main(argv: list[str]) -> int:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--workspace", type=Path, help="top folder of the west workspace")
    source.add_argument("--project", type=Path, action="append",
                        help="a project's Git work tree (repeatable)")
    parser.add_argument("--build-dir", type=Path, action="append", default=[],
                        help="a Zephyr build folder after CMake has run (repeatable)")
    parser.add_argument("--allow-ignored", action="append", default=[], metavar="GLOB",
                        help="allow ignored files whose path from the project root matches GLOB")
    args = parser.parse_args(argv)
    try:
        checker = Checker(args)
        if args.workspace is not None:
            projects = west_projects(args.workspace)
        else:
            projects = [(str(path), path) for path in args.project]
        causes, done = checker.run(projects)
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
