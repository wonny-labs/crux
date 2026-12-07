# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/framework/budgets/collect.py and scripts/framework/budgets/check.py.

The collector takes the firmware identity from scripts/firmware_identity.py, the one implementation."""

import hashlib
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
FIXTURES = pathlib.Path(__file__).resolve().parent / "fixtures"
sys.path.insert(0, str(ROOT / "scripts" / "framework" / "budgets"))
sys.path.insert(0, str(ROOT / "scripts"))

import check  # noqa: E402
import collect  # noqa: E402
import firmware_identity  # noqa: E402
import ci_map  # noqa: E402

CONFIG = b"CONFIG_MAIN_STACK_SIZE=4096\n# a comment with a path /home/runner\n# CONFIG_SHELL is not set\n\nCONFIG_LOG=y\n"
IMAGE = b"\x01\x02\x03\x04" * 8


# The exact lines that differed between the two workspaces of the rebuild comparison (CI run
# 46205735360); RUNNER_TEMP is /home/runner/work/_temp on the GitHub runner.
CI_TOPDIRS = ("/home/runner/work/_temp/first", "/home/runner/work/_temp/second/another/depth")
CI_PATH_LINES = (
    b'CONFIG_TF_PSA_CRYPTO_DISPATCH_DIR="{topdir}/modules/crypto/tf-psa-crypto/dispatch"\n'
    b'CONFIG_TF_PSA_CRYPTO_MODULE_DIR="{topdir}/modules/crypto/tf-psa-crypto"\n'
)


def write_build_info(build, topdir):
    """The build_info.yml that west build writes into the build directory, with the workspace."""
    (pathlib.Path(build) / "build_info.yml").write_text(
        f"west:\n  command: west build\n  topdir: {topdir}\n  version: 1.5.0\n"
    )


def make_build_dir(directory, config=CONFIG, topdir="/w/workspace"):
    build = pathlib.Path(directory)
    (build / "budget").mkdir(parents=True)
    (build / "zephyr").mkdir()
    shutil.copy(FIXTURES / "build.log", build / "budget" / "build.log")
    shutil.copy(FIXTURES / "rom_report.log", build / "budget" / "rom_report.log")
    shutil.copy(FIXTURES / "ram_report.log", build / "budget" / "ram_report.log")
    (build / "zephyr" / "zephyr.bin").write_bytes(IMAGE)
    (build / "zephyr" / ".config").write_bytes(config)
    if topdir is not None:
        write_build_info(build, topdir)
    return build


def identity_of(config, topdir, target=collect.TARGET):
    """crux-firmware-identity-v2 written out from its definition (docs/product-composition.md, "Identity")."""
    identity = {
        "algorithm": "crux-firmware-identity-v2",
        "target": target,
        "image_sha256": hashlib.sha256(IMAGE).hexdigest(),
        "configuration_sha256": hashlib.sha256(firmware_identity.workspace_mapped_config(config, topdir)).hexdigest(),
    }
    return hashlib.sha256(json.dumps(identity, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


class Collect(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.build = make_build_dir(pathlib.Path(self.directory.name) / "build")

    def test_collect_reads_regions(self):
        measurement = collect.collect(self.build, "base")
        self.assertEqual("base", measurement["config"])
        self.assertEqual(
            {"used": 32432, "size": 8 * 1024 * 1024}, measurement["regions"]["FLASH"]
        )
        self.assertEqual({"used": 4288, "size": 32 * 1024 * 1024}, measurement["regions"]["RAM"])
        self.assertEqual({"used": 0, "size": 128 * 1024}, measurement["regions"]["ITCM"])
        self.assertEqual(
            {"FLASH", "RAM", "ITCM", "DTCM", "OCRAM", "OCRAM2", "IDT_LIST"},
            set(measurement["regions"]),
        )

    def test_rom_and_ram_reports_kept_separate(self):
        measurement = collect.collect(self.build, "base")
        self.assertEqual(32080, measurement["rom_report"])
        self.assertEqual(4256, measurement["ram_report"])

    def test_image_size_and_hash(self):
        measurement = collect.collect(self.build, "base")
        self.assertEqual(len(IMAGE), measurement["zephyr_bin_size"])
        self.assertEqual(hashlib.sha256(IMAGE).hexdigest(), measurement["zephyr_bin_sha256"])

    def test_firmware_identity_follows_the_documented_definition(self):
        # image hash, plus the hash of .config without comments and blank lines but with
        # "# CONFIG_X is not set" lines and with the west workspace written as WEST_TOPDIR (none of
        # these values is a path), under the target and the algorithm name.
        config = b"CONFIG_MAIN_STACK_SIZE=4096\n# CONFIG_SHELL is not set\nCONFIG_LOG=y\n"
        identity = {
            "algorithm": "crux-firmware-identity-v2",
            "target": collect.TARGET,
            "image_sha256": hashlib.sha256(IMAGE).hexdigest(),
            "configuration_sha256": hashlib.sha256(config).hexdigest(),
        }
        expected = hashlib.sha256(
            json.dumps(identity, sort_keys=True, separators=(",", ":")).encode()
        ).hexdigest()
        self.assertEqual(expected, collect.collect(self.build, "base")["firmware_identity"])
        self.assertEqual(expected, identity_of(CONFIG, "/w/workspace"))

    def test_the_measurement_names_the_identity_algorithm(self):
        measurement = collect.collect(self.build, "base")
        self.assertEqual("crux-firmware-identity-v2", measurement["firmware_identity_algorithm"])
        self.assertEqual("crux-firmware-identity-v2", firmware_identity.ALGORITHM)

    def test_the_identity_is_the_same_for_the_two_workspaces_of_the_ci_rebuild(self):
        identities = []
        for index, topdir in enumerate(CI_TOPDIRS):
            config = CONFIG + CI_PATH_LINES.replace(b"{topdir}", topdir.encode())
            build = make_build_dir(pathlib.Path(self.directory.name) / f"ci{index}", config, topdir)
            identities.append(collect.collect(build, "base")["firmware_identity"])
            self.assertEqual(identity_of(config, topdir), identities[-1])
            self.assertEqual(
                firmware_identity.normalised_config(CONFIG) + CI_PATH_LINES.replace(b"{topdir}", b"WEST_TOPDIR"),
                firmware_identity.workspace_mapped_config(config, topdir),
            )
        self.assertEqual(identities[0], identities[1])
        # v1 hashed the path lines as they are, so it differed between the two workspaces.
        normalised = {firmware_identity.normalised_config(CONFIG + CI_PATH_LINES.replace(b"{topdir}", topdir.encode()))
                      for topdir in CI_TOPDIRS}
        self.assertEqual(2, len(normalised))

    def test_the_identity_keeps_every_value_of_the_configuration(self):
        topdir = CI_TOPDIRS[0]
        lines = CI_PATH_LINES.replace(b"{topdir}", topdir.encode())
        reference = collect.collect(
            make_build_dir(pathlib.Path(self.directory.name) / "ref", CONFIG + lines, topdir), "base"
        )["firmware_identity"]
        changed = {
            "another module": lines.replace(b"crypto/tf-psa-crypto", b"crypto/mbedtls"),
            "a path outside the workspace": lines.replace(topdir.encode(), b"/opt/elsewhere"),
            "a workspace that only shares a prefix": lines.replace(topdir.encode(), topdir.encode() + b"ly"),
        }
        for index, (name, other) in enumerate(changed.items()):
            with self.subTest(name):
                build = make_build_dir(pathlib.Path(self.directory.name) / f"c{index}", CONFIG + other, topdir)
                self.assertNotEqual(reference, collect.collect(build, "base")["firmware_identity"])

    def test_the_workspace_comes_from_the_build_info_that_west_build_writes(self):
        write_build_info(self.build, "/w/some/workspace")
        self.assertEqual("/w/some/workspace", firmware_identity.west_topdir(self.build))

    def test_a_build_without_a_recorded_workspace_is_an_error(self):
        (self.build / "build_info.yml").unlink()
        with self.assertRaisesRegex(ValueError, "build_info.yml"):
            collect.collect(self.build, "base")
        for text in ("cmake:\n  board:\n    name: x\n", "west:\n  command: west build\n",
                     "west:\n  topdir: ''\n", "- not a mapping\n"):
            with self.subTest(text=text):
                (self.build / "build_info.yml").write_text(text)
                with self.assertRaisesRegex(ValueError, "west topdir"):
                    firmware_identity.west_topdir(self.build)

    def test_configured_values_are_recorded(self):
        measurement = collect.collect(self.build, "base")
        self.assertEqual("4096", measurement["configured"]["CONFIG_MAIN_STACK_SIZE"])
        self.assertNotIn("CONFIG_SHELL", measurement["configured"])

    def test_units_are_scaled(self):
        text = (
            "Memory region         Used Size  Region Size  %age Used\n"
            "           FLASH:        2 KB         1 MB      0.20%\n"
            "             RAM:        1 MB         1 GB      0.10%\n"
        )
        self.assertEqual(
            {"FLASH": {"used": 2048, "size": 1048576}, "RAM": {"used": 1048576, "size": 1073741824}},
            collect.parse_regions(text),
        )

    def test_a_log_without_the_table_is_an_error(self):
        with self.assertRaises(ValueError):
            collect.parse_regions("[1/1] Linking\n")

    def test_a_report_without_a_total_is_an_error(self):
        with self.assertRaises(ValueError):
            collect.parse_report_total("nothing here\n")

    def test_a_missing_log_is_an_error(self):
        (self.build / "budget" / "ram_report.log").unlink()
        with self.assertRaises(FileNotFoundError):
            collect.collect(self.build, "base")


def measurement(regions, step="base"):
    return {"config": step, "regions": regions}


def limits(per_step):
    return {"min_free_percent": per_step}


class Check(unittest.TestCase):
    def test_check_passes_under_limit(self):
        m = measurement({"FLASH": {"used": 700, "size": 1000}})
        self.assertEqual([], check.check(m, limits({"base": {"FLASH": 25}})))

    def test_check_passes_exactly_at_the_limit(self):
        m = measurement({"FLASH": {"used": 750, "size": 1000}})
        self.assertEqual([], check.check(m, limits({"base": {"FLASH": 25}})))

    def test_check_fails_over_limit(self):
        m = measurement({"FLASH": {"used": 751, "size": 1000}})
        messages = check.check(m, limits({"base": {"FLASH": 25}}))
        self.assertEqual(1, len(messages))
        self.assertIn("FLASH", messages[0])
        self.assertIn("25", messages[0])

    def test_check_fails_when_a_region_is_full_or_overfull(self):
        m = measurement({"FLASH": {"used": 1200, "size": 1000}})
        self.assertEqual(1, len(check.check(m, limits({"base": {"FLASH": 0}}))))

    def test_check_fails_when_a_limited_region_is_not_measured(self):
        m = measurement({"FLASH": {"used": 1, "size": 1000}})
        messages = check.check(m, limits({"base": {"FLASH": 25, "OCRAM": 25}}))
        self.assertEqual(1, len(messages))
        self.assertIn("OCRAM", messages[0])
        self.assertIn("not measured", messages[0])

    def test_check_fails_when_a_measured_region_has_no_limit(self):
        m = measurement(
            {"FLASH": {"used": 1, "size": 1000}, "OCRAM": {"used": 1, "size": 1000}}
        )
        messages = check.check(m, limits({"base": {"FLASH": 25}}))
        self.assertEqual(1, len(messages))
        self.assertIn("OCRAM", messages[0])
        self.assertIn("no limit", messages[0])

    def test_check_fails_on_unknown_step(self):
        m = measurement({"FLASH": {"used": 1, "size": 1000}}, step="S9")
        messages = check.check(m, limits({"base": {"FLASH": 25}}))
        self.assertEqual(1, len(messages))
        self.assertIn("S9", messages[0])

    def test_check_reports_every_violation(self):
        m = measurement(
            {"FLASH": {"used": 900, "size": 1000}, "RAM": {"used": 900, "size": 1000}}
        )
        self.assertEqual(2, len(check.check(m, limits({"base": {"FLASH": 25, "RAM": 25}}))))

    def test_a_region_of_size_zero_fails(self):
        m = measurement({"FLASH": {"used": 0, "size": 0}})
        self.assertEqual(1, len(check.check(m, limits({"base": {"FLASH": 25}}))))

    def test_table_lists_every_region_with_its_free_percentage(self):
        m = measurement({"FLASH": {"used": 250, "size": 1000}})
        table = check.table(m)
        self.assertIn("FLASH", table)
        self.assertIn("75.0", table)


class DeclaredLimits(unittest.TestCase):
    def test_limits_file_declares_minimal_and_base_with_the_confirmed_margins(self):
        # The owner confirmed the 25 percent margins on 2026-12-07 (decision D4, issue #247).
        data = json.loads((ROOT / "tests" / "framework" / "fixture" / "image" / "budgets" / "limits.json").read_text())
        self.assertNotIn("placeholder", data["_comment"])
        self.assertIn("confirmed", data["_comment"])
        self.assertEqual(["minimal", "base"], list(data["min_free_percent"]))
        for step in ("minimal", "base"):
            self.assertEqual(
                {"FLASH", "RAM", "ITCM", "DTCM", "OCRAM", "OCRAM2", "IDT_LIST"},
                set(data["min_free_percent"][step]),
            )
            self.assertTrue(all(v == 25 for v in data["min_free_percent"][step].values()))

    def test_the_base_fixture_passes_the_declared_limits(self):
        data = json.loads((ROOT / "tests" / "framework" / "fixture" / "image" / "budgets" / "limits.json").read_text())
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        build = make_build_dir(pathlib.Path(directory.name) / "build")
        self.assertEqual([], check.check(collect.collect(build, "base"), data))


@ci_map.needs_workflows
class BudgetWorkflow(unittest.TestCase):
    """budget.yml runs one Budget job of scripts/ci/checks.toml per configuration; each runs
    scripts/ci/budget.sh, which holds the build, the configuration check and the summary."""

    def load(self):
        import yaml

        return yaml.safe_load((ROOT / ".github" / "workflows" / "framework.yml").read_text())

    def commands(self):
        job = self.load()["jobs"]["budget"]
        steps = "\n".join(step.get("run", "") for step in job["steps"])
        return steps + "\n" + (ROOT / "scripts" / "ci" / "budget.sh").read_text()

    def test_every_step_is_built_with_the_gate_required(self):
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", self.commands())

    def test_the_job_collects_checks_and_summarises(self):
        commands = self.commands()
        self.assertIn("scripts/framework/budgets/collect.py", commands)
        self.assertIn("scripts/framework/budgets/check.py", commands)
        self.assertIn("GITHUB_STEP_SUMMARY", commands)

    def test_the_job_covers_the_declared_steps_and_uploads_nothing(self):
        job = self.load()["jobs"]["budget"]
        steps = set(job["strategy"]["matrix"]["config"])
        data = json.loads((ROOT / "tests" / "framework" / "fixture" / "image" / "budgets" / "limits.json").read_text())
        self.assertTrue(steps <= set(data["min_free_percent"]))
        for step in job["steps"]:
            self.assertNotIn("upload-artifact", step.get("uses", ""))


class CommandLine(unittest.TestCase):
    def test_collect_then_check_through_the_command_line(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        build = make_build_dir(pathlib.Path(directory.name) / "build")
        out = pathlib.Path(directory.name) / "base.json"
        collected = subprocess.run(
            [sys.executable, str(ROOT / "scripts" / "framework" / "budgets" / "collect.py"), "--build-dir", str(build),
             "--config", "base", "--out", str(out)],
            capture_output=True, text=True,
        )
        self.assertEqual(0, collected.returncode, collected.stderr)
        checked = subprocess.run(
            [sys.executable, str(ROOT / "scripts" / "framework" / "budgets" / "check.py"), "--measurement", str(out),
             "--limits", str(ROOT / "tests" / "framework" / "fixture" / "image" / "budgets" / "limits.json")],
            capture_output=True, text=True,
        )
        self.assertEqual(0, checked.returncode, checked.stdout + checked.stderr)

    def test_collect_without_a_recorded_workspace_exits_two(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        build = make_build_dir(pathlib.Path(directory.name) / "build", topdir=None)
        collected = subprocess.run(
            [sys.executable, str(ROOT / "scripts" / "framework" / "budgets" / "collect.py"), "--build-dir", str(build),
             "--config", "base"],
            capture_output=True, text=True,
        )
        self.assertEqual(2, collected.returncode)
        self.assertIn("build_info.yml", collected.stderr)

    def test_check_exits_one_on_a_violation(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        measurement_path = pathlib.Path(directory.name) / "m.json"
        limits_path = pathlib.Path(directory.name) / "l.json"
        measurement_path.write_text(
            json.dumps(measurement({"FLASH": {"used": 999, "size": 1000}}))
        )
        limits_path.write_text(json.dumps(limits({"base": {"FLASH": 25}})))
        result = subprocess.run(
            [sys.executable, str(ROOT / "scripts" / "framework" / "budgets" / "check.py"), "--measurement",
             str(measurement_path), "--limits", str(limits_path)],
            capture_output=True, text=True,
        )
        self.assertEqual(1, result.returncode)
        self.assertIn("FLASH", result.stdout)


if __name__ == "__main__":
    unittest.main()
