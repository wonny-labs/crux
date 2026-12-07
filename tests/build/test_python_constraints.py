"""Checks for `scripts/requirements-constraints.txt`, the pip constraints file for the Python
requirements of the pinned Zephyr and MCUboot.

The file pins exact versions only (pip "Constraints Files"). The checks need no network. The coverage
checks read the requirement files from the west workspace and skip when its checkout is not at the
revision that `west.yml` pins, or is missing.
"""
import os
from pathlib import Path
import re
import subprocess
import unittest

REPO = Path(__file__).resolve().parents[2]
CONSTRAINTS = REPO / "scripts" / "requirements-constraints.txt"
WORKSPACE = Path(os.environ.get("CRUX_WORKSPACE", REPO.parent))
ZEPHYR_FILES = ("requirements-base.txt", "requirements-build-test.txt", "requirements-run-test.txt")
# Each install of those requirement files, and each documented one, passes the constraints file.
INSTALLERS = {
    "scripts/bootstrap-zephyr.sh": "$repo/scripts/requirements-constraints.txt",
    "scripts/test-boot-composition.sh": "$repo/scripts/requirements-constraints.txt",
    "scripts/test-boot-composition-emmc.sh": "$repo/scripts/requirements-constraints.txt",
    "scripts/ci/prepare-job.sh": "crux/scripts/requirements-constraints.txt",
    "scripts/ci/checks.toml": "crux/scripts/requirements-constraints.txt",
    "tests/framework/template/run.sh": "crux/scripts/requirements-constraints.txt",
    "tests/framework/product_integration/run.sh": "crux/scripts/requirements-constraints.txt",
    "tests/target/compare-mcuboot-crypto-backends.sh": "$repo/scripts/requirements-constraints.txt",
    "templates/hardware-module/ci/build.yml": "crux/scripts/requirements-constraints.txt",
    "docs/framework/native-setup.md": "crux/scripts/requirements-constraints.txt",
    "docs/boot-in-a-product.md": "<workspace>/crux/scripts/requirements-constraints.txt",
}
REQUIREMENTS = re.compile(r"(zephyr|mcuboot)/scripts/requirements")
PIN = re.compile(r"^([A-Za-z0-9][A-Za-z0-9._-]*)==([A-Za-z0-9.+!-]+)$")


def normalise(name):
    """PEP 503 name normalisation."""
    return re.sub(r"[-_.]+", "-", name).lower()


def constraints():
    pins = {}
    for line in CONSTRAINTS.read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        match = PIN.match(line)
        if not match:
            raise AssertionError(f"not an exact pin: {line!r}")
        pins[normalise(match.group(1))] = match.group(2)
    return pins


def requirement_names(text):
    names = set()
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if not line or line.startswith("-"):
            continue
        names.add(normalise(re.match(r"[A-Za-z0-9._-]+", line).group(0)))
    return names


def west_revision(project):
    text = (REPO / "west.yml").read_text()
    match = re.search(rf"- name: {project}\n(?:\s+\S.*\n)*?\s+revision: ([0-9a-f]{{40}})", text)
    if not match:
        raise AssertionError(f"no revision for {project} in west.yml")
    return match.group(1)


def checkout_at(path, revision):
    if not (path / ".git").exists():
        return False
    result = subprocess.run(["git", "-C", str(path), "rev-parse", "HEAD"],
                            capture_output=True, text=True, check=False)
    return result.returncode == 0 and result.stdout.strip() == revision


class PythonConstraintsTest(unittest.TestCase):
    def test_every_line_is_an_exact_pin(self):
        self.assertTrue(constraints())

    def test_header_names_the_pinned_zephyr_and_mcuboot_revisions(self):
        # A Zephyr or MCUboot update must come with new constraints.
        header = CONSTRAINTS.read_text()
        self.assertIn(f"zephyr {west_revision('zephyr')}", header)
        self.assertIn(f"mcuboot {west_revision('mcuboot')}", header)

    def test_explicit_pins_of_the_installers_match(self):
        # pip refuses `west==1.5.0` on the command line when the constraint names another version.
        pins = constraints()
        self.assertEqual(pins.get("west"), "1.5.0")
        dockerfile = (REPO / ".devcontainer" / "Dockerfile").read_text()
        self.assertIn(f"pytest=={pins.get('pytest')}", dockerfile)

    def test_installs_pass_the_constraints_file(self):
        for path, constraint in INSTALLERS.items():
            with self.subTest(path=path):
                commands = (REPO / path).read_text().replace("\\\n", " ").splitlines()
                installs = [line for line in commands if "pip install" in line and REQUIREMENTS.search(line)]
                self.assertTrue(installs)
                for line in installs:
                    self.assertRegex(line, rf'-c "?{re.escape(constraint)}"?(\s|$)')

    def test_zephyr_requirements_are_all_pinned(self):
        zephyr = WORKSPACE / "zephyr"
        if not checkout_at(zephyr, west_revision("zephyr")):
            self.skipTest(f"{zephyr} is not at the pinned Zephyr revision")
        names = set()
        for name in ZEPHYR_FILES:
            names |= requirement_names((zephyr / "scripts" / name).read_text())
        self.assertEqual(sorted(names - constraints().keys()), [])

    def test_mcuboot_requirements_are_all_pinned(self):
        mcuboot = WORKSPACE / "bootloader" / "mcuboot"
        if not checkout_at(mcuboot, west_revision("mcuboot")):
            self.skipTest(f"{mcuboot} is not at the pinned MCUboot revision")
        names = requirement_names((mcuboot / "scripts" / "requirements.txt").read_text())
        self.assertEqual(sorted(names - constraints().keys()), [])


if __name__ == "__main__":
    unittest.main()
