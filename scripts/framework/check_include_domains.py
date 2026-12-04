#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run the Crux product include check over the framework's files.

The two files of the check are files of this repository (ADR-0032):

    templates/product/check_domain_includes.py   run as: python3 <file> --product .
    templates/product/style/check-includes.sh    run as: bash <file>   (the style kit wrapper)

Without an option, this script runs both files of this tree, in that order. With --checker FILE or
--wrapper FILE, it runs only that file; the Boundary check job runs each of the two in-tree files
this way, as one check each. Every run happens from the root of a Git copy of the framework's
tracked files only (framework_trees.py), so the check covers the framework and not Crux's own
sources. A missing file stops the run before anything is executed.

Usage: python3 scripts/framework/check_include_domains.py [--repo DIR] [--checker FILE | --wrapper FILE]
Exit status: 0 the check passed, 1 or the checker's status when it reports violations,
2 the check could not run (a file is missing or cannot be started).
"""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import framework_trees  # noqa: E402

CHECKER = "templates/product/check_domain_includes.py"
WRAPPER = "templates/product/style/check-includes.sh"


class CheckError(Exception):
    """The check could not run. The message says why."""


def framework_copy(repo, directory):
    """A Git tree in directory with only the framework's tracked files of repo, at their paths.

    The product include check covers the framework's files, as it covered the framework's own
    repository before the import (ADR-0032), and not Crux's."""
    target = framework_trees.copy(repo, directory)
    if target == repo:
        return repo
    subprocess.run(["git", "-C", str(target), "init", "-q"], check=True)
    subprocess.run(["git", "-C", str(target), "add", "-A"], check=True)
    return target


def checker_command(checker):
    return [sys.executable, str(checker), "--product", "."]


def wrapper_command(wrapper):
    return ["bash", str(wrapper)]


def run_files(repo, files):
    """Run the given (path, command) pairs over one copy of the framework's files, in order."""
    for path, _ in files:
        if not path.is_file():
            raise CheckError(f"{path} not found")
    with tempfile.TemporaryDirectory() as directory:
        return run_commands(framework_copy(repo, directory), [command for _, command in files])


def run_commands(repo, commands):
    environment = dict(os.environ, PYTHON=sys.executable)
    for command in commands:
        print("+ " + " ".join(command), flush=True)
        try:
            status = subprocess.run(command, cwd=repo, env=environment).returncode
        except OSError as error:
            raise CheckError(f"cannot run {command[0]}: {error}")
        if status != 0:
            return status
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    default_repo = pathlib.Path(__file__).resolve().parents[2]
    parser.add_argument("--repo", default=default_repo, type=pathlib.Path,
                        help="root of this repository (default: the one holding this script)")
    given = parser.add_mutually_exclusive_group()
    given.add_argument("--checker", type=pathlib.Path,
                       help="run this check_domain_includes.py only")
    given.add_argument("--wrapper", type=pathlib.Path,
                       help="run this style/check-includes.sh only")
    args = parser.parse_args(argv)
    repo = args.repo.resolve()
    if args.checker:
        checker = args.checker.resolve()
        files = [(checker, checker_command(checker))]
    elif args.wrapper:
        wrapper = args.wrapper.resolve()
        files = [(wrapper, wrapper_command(wrapper))]
    else:
        checker, wrapper = repo / CHECKER, repo / WRAPPER
        files = [(checker, checker_command(checker)), (wrapper, wrapper_command(wrapper))]
    try:
        status = run_files(repo, files)
    except CheckError as error:
        print(f"check_include_domains: {error}", file=sys.stderr)
        return 2
    if status != 0:
        print(f"check_include_domains: the include check failed (status {status})",
              file=sys.stderr)
    else:
        print("check_include_domains: the include check passed")
    return status


if __name__ == "__main__":
    sys.exit(main())
