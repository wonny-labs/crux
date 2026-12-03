# SPDX-License-Identifier: Apache-2.0
"""Read the framework jobs of the CI map file scripts/ci/checks.toml for the tooling tests.

A job of .github/workflows/framework.yml (and a stage of the root Jenkinsfile) calls
scripts/ci/run-tier.sh, which runs the checks of a framework job of the map file: a job whose name
starts with framework-. data() returns those jobs and their checks only; the Crux jobs of the same
file are checked by tests/build/test_ci_tiers.py. The tests that read what a job runs read those
checks. Python 3.11 or later reads the file (tomllib); on an older Python the tests that need
it skip with that reason, and CI runs them on Python 3.12.
"""

import pathlib
import unittest

try:
    import tomllib
except ModuleNotFoundError:  # Python 3.10 and older
    tomllib = None

ROOT = pathlib.Path(__file__).resolve().parents[3]
MAP = ROOT / "scripts" / "ci" / "checks.toml"
PREPARE = ROOT / "scripts" / "ci" / "prepare-job.sh"
BUDGET = ROOT / "scripts" / "ci" / "budget.sh"
# The prefix of the framework jobs in the map file.
PREFIX = "framework-"

needs_tomllib = unittest.skipIf(
    tomllib is None, "reading scripts/ci/checks.toml needs Python 3.11 or later (tomllib)")

# A copy of the repository without .github/ runs CI through the Jenkinsfile only; a test that reads a
# workflow skips there (docs/ci.md#copies-without-github).
needs_workflows = unittest.skipUnless((ROOT / ".github" / "workflows").is_dir(),
                                      "this copy has no .github/workflows; see docs/ci.md#copies-without-github")

# The first lines of a check that moves to the west workspace folder and sets ZEPHYR_BASE there.
WORKSPACE_LINES = ("cd ..", 'export ZEPHYR_BASE="$PWD/zephyr"')


def data():
    """The map file with only the framework jobs and their checks."""
    whole = tomllib.loads(MAP.read_text())
    whole["jobs"] = {name: job for name, job in whole["jobs"].items() if name.startswith(PREFIX)}
    whole["check"] = [c for c in whole["check"] if c["job"].startswith(PREFIX)]
    return whole


def checks(job=None):
    """The checks of the map file, or of one job, in run order."""
    return [c for c in data()["check"] if job is None or c["job"] == job]


def check(check_id):
    found = [c for c in data()["check"] if c["id"] == check_id]
    assert len(found) == 1, f"{check_id}: {len(found)} checks"
    return found[0]


def run(check_id):
    return check(check_id)["run"]


def ids(job):
    return [c["id"] for c in checks(job)]


def commands(job):
    """The text of every check of a job, as the tests read the steps of a workflow job."""
    return "\n".join(c["run"] for c in checks(job))


def job_env(job):
    return data()["jobs"][job].get("env", {})


def command(check_id):
    """The command of a check without the lines that move it to the workspace folder.

    A check runs from the repository root; one that ran from the workspace folder as a workflow
    step starts with `cd ..` (and sets ZEPHYR_BASE there). The rest is the step's command.
    """
    lines = run(check_id).splitlines()
    while lines and lines[0] in WORKSPACE_LINES:
        lines.pop(0)
    return "\n".join(lines) + "\n"


def prepare_branch(job):
    """The commands that scripts/ci/prepare-job.sh runs for a job, from its case statement."""
    text = PREPARE.read_text()
    lines = text.splitlines()
    for index, line in enumerate(lines):
        stripped = line.strip()
        if stripped.endswith(")") and not stripped.startswith("#"):
            labels = [label.strip() for label in stripped[:-1].split("|") if label.strip() != "*"]
            if job in labels or any(label.endswith("*") and job.startswith(label[:-1]) for label in labels):
                body = []
                for following in lines[index + 1:]:
                    if following.strip() == ";;":
                        break
                    body.append(following)
                return "\n".join(body)
    raise AssertionError(f"scripts/ci/prepare-job.sh has no branch for {job}")


def budget_rows():
    """The Budget configurations in the order of the map file: name -> row.

    A row has the keys config, conf, overlay and require of the job env of framework-budget-<name>, which
    scripts/ci/budget.sh reads, and group "mbed" when a check of the job switches the Mbed TLS
    group on.
    """
    rows = {}
    for job, values in data()["jobs"].items():
        if not job.startswith(PREFIX + "budget-"):
            continue
        env = values.get("env", {})
        row = {"config": env["CONFIG"], "conf": env["CONF"], "overlay": env["OVERLAY"],
               "require": env["REQUIRE"]}
        if any("+crux-secure-management" in c["run"] for c in checks(job)):
            row["group"] = "mbed"
        rows[job[len(PREFIX + "budget-"):]] = row
    return rows


# The files of scripts/ci that the framework jobs use besides the map file and the shared runner.
FRAMEWORK_CI_FILES = ("apt-install.sh", "budget.sh", "devcontainer-exec.sh", "install-sdk.sh",
                      "match-vulnerabilities.sh", "prepare-job.sh", "requirements-tools.txt", "secret-scan.sh",
                      "west-framework.yml", "check-patch-range.sh", "run-tier.sh", "tiers.py")
# The files of FRAMEWORK_CI_FILES that every job shares; the others serve the framework jobs only.
SHARED_CI_FILES = ("check-patch-range.sh", "run-tier.sh", "tiers.py")


def ci_sources():
    """The text files of the framework jobs' CI: the map file and the scripts of scripts/ci that they use."""
    return sorted([MAP, *(ROOT / "scripts" / "ci" / name for name in FRAMEWORK_CI_FILES)])
