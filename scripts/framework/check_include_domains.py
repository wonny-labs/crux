#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run the Crux product include check from a local Crux checkout, with the hashes that CI pins.

The Boundary check job of .github/workflows/framework-ci.yml downloads two files of Crux from a pinned
commit, checks their SHA-256 and runs them on this repository:

    templates/product/check_domain_includes.py   run as: python3 <file> --product .
    templates/product/style/check-includes.sh    run as: bash <file>   (the style kit wrapper)

This script does the same without a download. It takes both files from a Crux checkout, checks
each against its pinned SHA-256 and runs them in that order from the root of this repository. A
file that is missing or has another hash stops the run before anything is executed.

The pins have one source. When .github/workflows/framework-ci.yml exists, they are read from the env of
those two steps (CHECK_COMMIT, CHECK_SHA256, KIT_COMMIT, CHECKER_SHA256, WRAPPER_SHA256). In a
checkout without .github, they are read from scripts/framework/include-check-pins.json, which a test keeps
equal to ci.yml while ci.yml exists.

The Crux checkout is --crux-root, or else this repository when it holds both files (the
framework is part of Crux, ADR-0032), or else the folder crux beside it. The deprecated folder name
crux-pilot of older clones is still accepted, with a note. The checkout's own revision is not checked: a
revision other than the pinned commit passes when both files are the same.

CI downloads both files from the pinned commit and checks their SHA-256 itself. It then passes the
checked file with --checker FILE or --wrapper FILE, and this script runs only that file, without
reading the pins, over the same copy of the framework's files.

Usage: python3 scripts/framework/check_include_domains.py [--repo DIR] [--crux-root DIR]
       python3 scripts/framework/check_include_domains.py [--repo DIR] --checker FILE | --wrapper FILE
Exit status: 0 the check passed, 1 or the checker's status when it reports violations,
2 the check could not run (pins unreadable, Crux checkout or file missing, hash differs).
"""

import argparse
import hashlib
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import framework_trees  # noqa: E402

CHECKER = "templates/product/check_domain_includes.py"
WRAPPER = "templates/product/style/check-includes.sh"
WORKFLOW = pathlib.Path(".github") / "workflows" / "framework-ci.yml"
DATA_FILE = pathlib.Path("scripts") / "framework" / "include-check-pins.json"
# crux-pilot is the deprecated folder name of clones made before the rename, accepted with a note.
OLD_CRUX_FOLDER = "crux-pilot"
CRUX_FOLDERS = ("crux", OLD_CRUX_FOLDER)
WORKFLOW_KEYS = ("CHECK_COMMIT", "CHECK_SHA256", "KIT_COMMIT", "CHECKER_SHA256", "WRAPPER_SHA256")
SHA256 = re.compile(r"^[0-9a-f]{64}$")
COMMIT = re.compile(r"^[0-9a-f]{40}$")


class CheckError(Exception):
    """The check could not run. The message says why."""


def read_workflow_pins(path):
    """Read the pins of the two include check steps from ci.yml, without a YAML library.

    Each key must appear exactly once as `KEY: value`. The two checker hashes and the two commits
    must be equal, because both steps run the same checker from the same commit.
    """
    text = pathlib.Path(path).read_text()
    values = {}
    for key in WORKFLOW_KEYS:
        found = re.findall(rf"^\s*{key}:\s*([0-9a-f]+)\s*$", text, re.MULTILINE)
        if len(found) != 1:
            raise CheckError(f"{path}: expected {key} exactly once, found {len(found)}")
        values[key] = found[0]
    if values["CHECK_SHA256"] != values["CHECKER_SHA256"]:
        raise CheckError(f"{path}: CHECK_SHA256 and CHECKER_SHA256 differ; both steps must pin "
                         "the same checker")
    if values["CHECK_COMMIT"] != values["KIT_COMMIT"]:
        raise CheckError(f"{path}: CHECK_COMMIT and KIT_COMMIT differ")
    return validate(
        {"commit": values["CHECK_COMMIT"],
         "files": {CHECKER: values["CHECK_SHA256"], WRAPPER: values["WRAPPER_SHA256"]}},
        path,
    )


def read_data_pins(path):
    """Read the pins from the data file that stands in for ci.yml in a checkout without it."""
    try:
        data = json.loads(pathlib.Path(path).read_text())
    except FileNotFoundError:
        raise CheckError(f"{path} not found, and there is no {WORKFLOW} to read the pins from")
    except (OSError, ValueError) as error:
        raise CheckError(f"{path}: cannot read the pins: {error}")
    return validate(data, path)


def validate(pins, source):
    if not isinstance(pins, dict) or set(pins) != {"commit", "files"}:
        raise CheckError(f"{source}: the pins need exactly the keys commit and files")
    if not isinstance(pins["commit"], str) or not COMMIT.match(pins["commit"]):
        raise CheckError(f"{source}: the commit is not a 40-digit hash")
    files = pins["files"]
    if not isinstance(files, dict) or set(files) != {CHECKER, WRAPPER}:
        raise CheckError(f"{source}: the files must be exactly {CHECKER} and {WRAPPER}")
    for name, digest in files.items():
        if not isinstance(digest, str) or not SHA256.match(digest):
            raise CheckError(f"{source}: the SHA-256 of {name} is not 64 hexadecimal digits")
    pins["source"] = str(source)
    return pins


def load_pins(repo):
    workflow = repo / WORKFLOW
    if workflow.is_file():
        return read_workflow_pins(workflow)
    return read_data_pins(repo / DATA_FILE)


def find_crux_root(repo, given):
    if given is not None:
        root = pathlib.Path(given)
        if not root.is_dir():
            raise CheckError(f"the Crux checkout {root} does not exist")
        return root.resolve()
    # The framework lives in the Crux repository (ADR-0032): the two files are in this tree.
    if (repo / CHECKER).is_file() and (repo / WRAPPER).is_file():
        return repo
    for name in CRUX_FOLDERS:
        candidate = repo.parent / name
        if candidate.is_dir():
            if name == OLD_CRUX_FOLDER:
                print("note: the folder name crux-pilot is deprecated; rename the Crux folder to crux. "
                      "See docs/product-composition.md#old-name-crux-pilot", file=sys.stderr)
            return candidate.resolve()
    names = " or ".join(str(repo.parent / name) for name in CRUX_FOLDERS)
    raise CheckError(f"no Crux checkout at {names}; pass its folder with --crux-root")


def verify(crux_root, pins):
    """Return the paths of the checker and the wrapper after their hashes matched the pins."""
    paths = {}
    for name, expected in pins["files"].items():
        path = crux_root / name
        if not path.is_file():
            raise CheckError(f"{name} not found in the Crux checkout {crux_root}")
        actual = hashlib.sha256(path.read_bytes()).hexdigest()
        if actual != expected:
            raise CheckError(
                f"SHA-256 of {path} is {actual}, but {pins['source']} pins {expected} "
                f"(taken from Crux commit {pins['commit']}). Update the Crux checkout, or "
                "repin in ci.yml and the data file together."
            )
        paths[name] = path
    return paths[CHECKER], paths[WRAPPER]


def framework_copy(repo, directory):
    """A Git tree in directory with only the framework's tracked files of repo, at their paths.

    The framework is part of the Crux repository (ADR-0032); the product include check covers the
    framework's files, as it covered the framework's own repository before, and not Crux's."""
    target = framework_trees.copy(repo, directory)
    if target == repo:
        return repo
    subprocess.run(["git", "-C", str(target), "init", "-q"], check=True)
    subprocess.run(["git", "-C", str(target), "add", "-A"], check=True)
    return target


def run(repo, checker, wrapper, in_tree=False):
    """Run the checker, then the wrapper, from the repository root, as the workflow does. With the
    two files in this tree (in_tree), they run over a copy of the framework's files only."""
    if not in_tree:
        return run_in(repo, checker, wrapper)
    with tempfile.TemporaryDirectory() as directory:
        return run_in(framework_copy(repo, directory), checker, wrapper)


def checker_command(checker):
    return [sys.executable, str(checker), "--product", "."]


def wrapper_command(wrapper):
    return ["bash", str(wrapper)]


def run_in(repo, checker, wrapper):
    return run_commands(repo, (checker_command(checker), wrapper_command(wrapper)))


def run_given(repo, path, command):
    """Run one file that the caller has checked, over the copy of the framework's files."""
    if not path.is_file():
        raise CheckError(f"{path} not found")
    with tempfile.TemporaryDirectory() as directory:
        return run_commands(framework_copy(repo, directory), (command,))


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
    parser.add_argument("--crux-root", default=None,
                        help="Crux checkout (default: crux, or the deprecated crux-pilot, beside the repository)")
    given = parser.add_mutually_exclusive_group()
    given.add_argument("--checker", type=pathlib.Path,
                       help="run this checked copy of check_domain_includes.py only, without pins")
    given.add_argument("--wrapper", type=pathlib.Path,
                       help="run this checked copy of style/check-includes.sh only, without pins")
    args = parser.parse_args(argv)
    if (args.checker or args.wrapper) and args.crux_root:
        parser.error("--crux-root does not apply to --checker or --wrapper")
    repo = args.repo.resolve()
    try:
        if args.checker:
            checker = args.checker.resolve()
            status = run_given(repo, checker, checker_command(checker))
        elif args.wrapper:
            wrapper = args.wrapper.resolve()
            status = run_given(repo, wrapper, wrapper_command(wrapper))
        else:
            status = run_pinned(repo, args.crux_root)
    except CheckError as error:
        print(f"check_include_domains: {error}", file=sys.stderr)
        return 2
    if status != 0:
        print(f"check_include_domains: the include check failed (status {status})",
              file=sys.stderr)
    else:
        print("check_include_domains: the include check passed")
    return status


def run_pinned(repo, crux_root_option):
    """Check the two files of a local Crux checkout against the pins, then run both."""
    pins = load_pins(repo)
    crux_root = find_crux_root(repo, crux_root_option)
    print(f"check_include_domains: pins from {pins['source']}, Crux checkout {crux_root}",
          flush=True)
    checker, wrapper = verify(crux_root, pins)
    return run(repo, checker, wrapper, in_tree=crux_root == repo)

if __name__ == "__main__":
    sys.exit(main())
