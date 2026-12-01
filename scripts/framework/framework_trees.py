# SPDX-License-Identifier: Apache-2.0
"""The paths of this repository that belong to the optional framework (ADR-0032).

The framework's own repository-wide checks (SPDX header, framework names, public text, product
identifiers) cover these paths. Crux's own files have Crux's own checks. A repository that holds
none of these paths, such as the small fixture trees of the tests, is checked as a whole.
"""

import pathlib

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
