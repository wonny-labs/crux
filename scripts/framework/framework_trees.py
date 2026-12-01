# SPDX-License-Identifier: Apache-2.0
"""The paths of this repository that belong to the optional framework (ADR-0032).

The framework's own repository-wide checks (SPDX header, framework names, public text, product
identifiers) cover these paths. Crux's own files have Crux's own checks. A repository that holds
none of these paths, such as the small fixture trees of the tests, is checked as a whole.

    python3 scripts/framework/framework_trees.py --copy DIR

copies the framework's tracked files of the current repository into DIR, at their paths, and prints
the folder to check: DIR, or the repository itself when it holds no framework path.
"""

import argparse
import pathlib
import shutil
import subprocess
import sys

# The base image and the product template, test fixtures until the starter image change (ADR-0032
# M2); one name each, so that the later move changes one line. Both lie under tests/framework.
APPLICATION = "tests/framework/fixture/image"
TEMPLATE = "tests/framework/fixture/product_template"

TREES = (
    "framework",
    APPLICATION,
    TEMPLATE,
    "tests/framework",
    "scripts/framework",
    "docs/framework",
    ".gitleaksignore",
)
WORKFLOWS = ":(glob).github/workflows/framework-*.yml"


def pathspecs(repo):
    """Git pathspecs of the framework paths that exist under repo, or [] for the whole tree."""
    repo = pathlib.Path(repo)
    found = [tree for tree in TREES if (repo / tree).exists()]
    if not found:
        return []
    if any((repo / ".github" / "workflows").glob("framework-*.yml")):
        found.append(WORKFLOWS)
    return found


def copy(repo, directory):
    """Copy the tracked files of the framework paths of repo into directory, at their paths.

    Returns directory, or repo itself when repo holds no framework path (it is checked whole)."""
    repo = pathlib.Path(repo)
    specs = pathspecs(repo)
    if not specs:
        return repo
    names = subprocess.run(["git", "-C", str(repo), "ls-files", "-z", "--", *specs], check=True,
                           capture_output=True).stdout.decode().split("\0")
    target = pathlib.Path(directory)
    for name in filter(None, names):
        source = repo / name
        if source.is_file():
            (target / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target / name)
    return target


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--copy", required=True, type=pathlib.Path, metavar="DIR",
                        help="copy the framework's tracked files into DIR and print the folder")
    args = parser.parse_args(argv)
    print(copy(pathlib.Path.cwd(), args.copy))
    return 0


if __name__ == "__main__":
    sys.exit(main())
