# SPDX-License-Identifier: Apache-2.0
"""Check that the target venv requirements pin what the bench tools import.

The bench and S2 freeze (`tests/target/bench_image.py`, `tests/target/prepare_m5_network.py`) read
`build_info.yml` through `scripts/record-build-provenance.py`, which needs PyYAML. A venv made from
`tests/target/requirements.txt` alone has no west, so the file must pin PyYAML itself, at the version
that the project pins elsewhere. Only the standard library is used.
"""
from pathlib import Path
import re
import unittest

REPO = Path(__file__).resolve().parents[2]
TARGET = REPO / "tests/target"
HOST = REPO / ".github/workflows/host.yml"
NO_GITHUB = "this copy has no .github/workflows; see docs/ci.md#copies-without-github"


def normalised(name):
    """The package name as PEP 503 compares it."""
    return re.sub(r"[-_.]+", "-", name).lower()


def pins(path):
    """Return {normalised name: version} for the `name==version` lines of a requirements file."""
    found = {}
    for line in path.read_text().splitlines():
        match = re.fullmatch(r"\s*([A-Za-z0-9][A-Za-z0-9._-]*)==([^\s;#]+)\s*(#.*)?", line)
        if match:
            found[normalised(match[1])] = match[2]
    return found


class TargetRequirementsTest(unittest.TestCase):
    def test_pyyaml_is_pinned_like_the_hab_constraints(self):
        target = pins(TARGET / "requirements.txt")
        self.assertIn("pyyaml", target, "record-build-provenance.py needs PyYAML to read build_info.yml")
        self.assertEqual(pins(TARGET / "hab-constraints.txt")["pyyaml"], target["pyyaml"])

    @unittest.skipUnless(HOST.parent.is_dir(), NO_GITHUB)  # a missing host.yml fails
    def test_pyyaml_matches_the_host_ci_pin(self):
        host = set(re.findall(r"\bpyyaml==(\S+)", HOST.read_text(), re.IGNORECASE))
        self.assertEqual({pins(TARGET / "requirements.txt").get("pyyaml")}, host)


if __name__ == "__main__":
    unittest.main()
