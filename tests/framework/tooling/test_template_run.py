# SPDX-License-Identifier: Apache-2.0
"""Checks of tests/framework/template/run.sh, the template check of criterion 47, with fakes in place of west,
the image and the host timeout.

The rules held here:

- the workspace step follows the joining steps of templates/product/README.md with the commit of the clone
  that runs it, clones that commit before west update, checks the resolved project list, the
  framework's commit and the template checks of the copy, and refuses a folder that it did not make;
- the build steps use the verified Zephyr gate; the native_sim build checks that the framework is the
  project of the workspace, and the board build refuses the options of a development build;
- the run step passes only when the log shows init and then start of the template's descriptor;
- the template's build file and path check runs for every change in the job framework-tooling; the
  native_sim steps of this script run in the job framework-template in the full tier, and the board
  build nightly in the job framework-base, where the Zephyr SDK is.
"""

import os
import pathlib
import re
import stat
import subprocess
import tempfile
import unittest

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
RUN = ROOT / "tests" / "framework" / "template" / "run.sh"
NATIVE_OPTIONS = ("CONFIG_ZEPHYR_CRUX_MODULE=y", "CONFIG_CRUX_FRAMEWORK=y",
                  "CONFIG_CRUX_FRAMEWORK_SUPERVISION=y", "CONFIG_CRUX_FRAMEWORK_MANAGEMENT=y",
                  "CONFIG_CRUX_FRAMEWORK_CLI_SERIAL=y", "CONFIG_CRUX_FRAMEWORK_TIME_SYNC=y")
BOARD_OPTIONS = NATIVE_OPTIONS + ("CONFIG_STACK_CANARIES=y", "CONFIG_HW_STACK_PROTECTION=y", "CONFIG_RETENTION=y")
# The signed build: the application as MCUboot's RAM load image, and MCUboot as
# templates/product/app/sysbuild/ configures it.
SIGNED_OPTIONS = ("CONFIG_BOOTLOADER_MCUBOOT=y", "CONFIG_MCUBOOT_BOOTLOADER_MODE_RAM_LOAD_WITH_REVERT=y")
MCUBOOT_OPTIONS = ("CONFIG_BOOT_RAM_LOAD=y", "CONFIG_BOOT_RAM_LOAD_REVERT=y", "CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256=y",
                   "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_START=0x80000000",
                   "CONFIG_BOOT_IMAGE_EXECUTABLE_RAM_SIZE=33554432")

# A fake west: `west build ... -d DIR ...` writes the outputs of a build into DIR from the variables
# FAKE_CONFIG and FAKE_DTS, and the module list names FAKE_MODULE. With --sysbuild it writes the
# image folders app (FAKE_CONFIG with FAKE_SIGNED_CONFIG) and mcuboot (FAKE_MCUBOOT_CONFIG) as
# sysbuild does, without the output named by FAKE_SKIP. Anything else fails.
FAKE_WEST = """#!/usr/bin/env bash
set -euo pipefail
if [[ "$1" == spdx ]]; then
    echo "west $*"
    exit "${FAKE_SPDX:-0}"
fi
[[ "$1" == build ]] || exit 9
dir=
sysbuild=
while [[ $# -gt 0 ]]; do
    if [[ "$1" == -d ]]; then dir=$2; shift; fi
    if [[ "$1" == --sysbuild ]]; then sysbuild=1; fi
    shift
done
if [[ -n "$sysbuild" ]]; then
    rm -rf "$dir"  # as -p always does
    mkdir -p "$dir/app/zephyr" "$dir/mcuboot/zephyr"
    printf '%b' "$FAKE_CONFIG$FAKE_SIGNED_CONFIG" > "$dir/app/zephyr/.config"
    printf '%b' "$FAKE_DTS" > "$dir/app/zephyr/zephyr.dts"
    printf '%b' "$FAKE_MCUBOOT_CONFIG" > "$dir/mcuboot/zephyr/.config"
    for output in app/zephyr/zephyr.bin app/zephyr/zephyr.signed.bin app/zephyr/zephyr.signed.confirmed.bin \\
        mcuboot/zephyr/zephyr.bin; do
        [[ "$output" == "${FAKE_SKIP:-}" ]] || printf x > "$dir/$output"
    done
    exit 0
fi
mkdir -p "$dir/zephyr"
printf '%b' "$FAKE_CONFIG" > "$dir/zephyr/.config"
printf '%b' "$FAKE_DTS" > "$dir/zephyr/zephyr.dts"
printf '%s:%s\\n' crux "$FAKE_MODULE" > "$dir/zephyr_modules.txt"
: > "$dir/zephyr/zephyr.bin"
: > "$dir/zephyr/zephyr.elf"
"""
# A fake Python for the signed build: `-m pip` does nothing, and `imgtool.py verify -k KEY IMAGE`
# prints its arguments and exits with FAKE_VERIFY (0 by default).
FAKE_PYTHON = """#!/usr/bin/env bash
[[ "$1" == -m && "$2" == pip ]] && exit 0
if [[ "$1" == */imgtool.py ]]; then
    echo "imgtool $*"
    exit "${FAKE_VERIFY:-0}"
fi
if [[ "$1" == */check-spdx-output.py ]]; then
    echo "check-spdx-output $*"
    exit 0
fi
exit 9
"""
# A host timeout for any host: drop -k SECONDS and the duration, run the rest.
FAKE_TIMEOUT = """#!/usr/bin/env bash
[[ "$1" == -k ]] && shift 2
shift
exec "$@"
"""


def executable(path, text):
    path.write_text(text)
    path.chmod(path.stat().st_mode | stat.S_IXUSR)


class Fakes:
    """A workspace folder made as the script makes it, and a folder of fake commands."""

    def __init__(self):
        self._dir = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self._dir.name)
        self.folder = self.root / "workspace"
        (self.folder / ".west").mkdir(parents=True)
        (self.folder / ".template-workspace").write_text("")
        self.bin = self.root / "bin"
        self.bin.mkdir()
        executable(self.bin / "west", FAKE_WEST)
        executable(self.bin / "timeout", FAKE_TIMEOUT)
        executable(self.bin / "python", FAKE_PYTHON)
        # MCUboot as west update fetches it with the group crux-boot on.
        mcuboot = self.folder / "bootloader" / "mcuboot"
        (mcuboot / "scripts").mkdir(parents=True)
        (mcuboot / "scripts" / "requirements.txt").write_text("")
        (mcuboot / "scripts" / "imgtool.py").write_text("")
        (mcuboot / "root-ec-p256.pem").write_text("public test key stand-in\n")

    def image(self, lines, status=0):
        exe = self.folder / "build" / "native_sim" / "zephyr" / "zephyr.exe"
        exe.parent.mkdir(parents=True, exist_ok=True)
        body = "".join(f"echo '{line}'\n" for line in lines)
        executable(exe, f"#!/usr/bin/env bash\necho \"args: $*\"\n{body}exit {status}\n")

    def run(self, step, **env):
        return subprocess.run(["bash", str(RUN), step, str(self.folder)], capture_output=True, text=True,
                              env={**os.environ, "PATH": f"{self.bin}{os.pathsep}{os.environ['PATH']}",
                                   "CRUX_TEMPLATE_ANY_HOST": "1", "PYTHON": str(self.bin / "python"), **env})

    def close(self):
        self._dir.cleanup()


class RunStep(unittest.TestCase):
    def setUp(self):
        self.fakes = Fakes()
        self.addCleanup(self.fakes.close)

    def test_init_then_start_passes_and_the_simulation_stops_at_a_time_limit(self):
        self.fakes.image(["<inf> crux.framework: step", "<inf> app.product: init",
                          "<inf> app.product: start"])
        result = self.fakes.run("run")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("args: --stop_at=30", result.stdout)

    def test_start_before_init_fails(self):
        self.fakes.image(["<inf> app.product: start", "<inf> app.product: init"])
        self.assertEqual(1, self.fakes.run("run").returncode)

    def test_a_missing_entry_fails(self):
        for lines in (["<inf> app.product: init"], ["<inf> app.product: start"], []):
            with self.subTest(lines=lines):
                self.fakes.image(lines)
                self.assertEqual(1, self.fakes.run("run").returncode)

    def test_lines_without_the_log_source_of_the_product_fail(self):
        # The tag product is not declared: its lines print under the module of Crux Logging.
        self.fakes.image(["<inf> crux_logging: product: init", "<inf> crux_logging: product: start"])
        self.assertEqual(1, self.fakes.run("run").returncode)

    def test_an_image_that_fails_fails(self):
        self.fakes.image(["<inf> app.product: init", "<inf> app.product: start"], status=3)
        self.assertEqual(1, self.fakes.run("run").returncode)


class BuildSteps(unittest.TestCase):
    def setUp(self):
        self.fakes = Fakes()
        self.addCleanup(self.fakes.close)

    def build(self, step, options, dts="crux-watchdog0 crux_framework_storage crux_framework_retained\n", module=None,
              signed=SIGNED_OPTIONS, mcuboot=MCUBOOT_OPTIONS, **env):
        module = module or str(self.fakes.folder / "crux")
        return self.fakes.run(step, FAKE_CONFIG="\\n".join(options) + "\\n", FAKE_DTS=dts, FAKE_MODULE=module,
                              FAKE_SIGNED_CONFIG="".join(f"{o}\\n" for o in signed),
                              FAKE_MCUBOOT_CONFIG="".join(f"{o}\\n" for o in mcuboot), **env)

    def test_the_native_sim_build_passes_with_the_framework_of_the_workspace(self):
        result = self.build("build", NATIVE_OPTIONS)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_the_native_sim_build_fails_without_a_service_or_with_another_module(self):
        for missing in NATIVE_OPTIONS:
            with self.subTest(missing=missing):
                self.assertEqual(1, self.build("build", [o for o in NATIVE_OPTIONS if o != missing]).returncode)
        self.assertEqual(1, self.build("build", NATIVE_OPTIONS, module="/elsewhere/crux").returncode)

    def test_the_board_build_passes_with_the_product_options(self):
        result = self.build("board", BOARD_OPTIONS)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("No flash", result.stdout)

    def test_the_board_build_refuses_a_development_option(self):
        for option in ("CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG=y", "CONFIG_FAKE_ENTROPY_NATIVE_SIM=y",
                       "CONFIG_TEST_RANDOM_GENERATOR=y", "CONFIG_SHELL=y", "CONFIG_TASK_WDT_HW_FALLBACK=y",
                       "CONFIG_CRUX_DEVELOPMENT_IMAGE=y", "CONFIG_CRUX_WEB_PLAIN_HTTP_FOR_TESTS=y"):
            with self.subTest(option=option):
                self.assertEqual(1, self.build("board", BOARD_OPTIONS + (option,)).returncode)

    def test_the_board_build_needs_the_hardening_and_the_devicetree_roles(self):
        for missing in BOARD_OPTIONS:
            with self.subTest(missing=missing):
                self.assertEqual(1, self.build("board", [o for o in BOARD_OPTIONS if o != missing]).returncode)
        self.assertEqual(1, self.build("board", BOARD_OPTIONS, dts="crux_framework_storage\n").returncode)

    def test_the_board_step_also_builds_and_verifies_the_signed_image(self):
        result = self.build("board", BOARD_OPTIONS)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        key = self.fakes.folder / "bootloader" / "mcuboot" / "root-ec-p256.pem"
        signed = self.fakes.folder / "build" / "signed" / "app" / "zephyr" / "zephyr.signed.bin"
        self.assertIn(f"imgtool {key.parent}/scripts/imgtool.py verify -k {key} {signed}", result.stdout)
        self.assertIn("published development key", result.stdout)

    def test_the_signed_build_needs_the_mcuboot_image_of_the_product_and_the_mode(self):
        for missing in SIGNED_OPTIONS:
            with self.subTest(missing=missing):
                self.assertEqual(1, self.build("board", BOARD_OPTIONS,
                                               signed=[o for o in SIGNED_OPTIONS if o != missing]).returncode)
        for missing in MCUBOOT_OPTIONS:
            with self.subTest(missing=missing):
                self.assertEqual(1, self.build("board", BOARD_OPTIONS,
                                               mcuboot=[o for o in MCUBOOT_OPTIONS if o != missing]).returncode)

    def test_the_signed_build_keeps_the_options_of_a_product_build(self):
        # A development option in the signed application fails it, though the plain build passed.
        self.assertEqual(1, self.build("board", BOARD_OPTIONS, signed=SIGNED_OPTIONS + ("CONFIG_SHELL=y",)).returncode)

    def test_mcuboot_shares_no_boot_data_with_the_template(self):
        # The framework's retained region sits where Crux's boot composition puts the shared data.
        for option in ("CONFIG_BOOT_SHARE_DATA=y", "CONFIG_BOOT_SHARE_BACKEND_RETENTION=y"):
            with self.subTest(option=option):
                self.assertEqual(1, self.build("board", BOARD_OPTIONS, mcuboot=MCUBOOT_OPTIONS + (option,)).returncode)

    def test_the_signed_build_needs_every_image(self):
        for output in ("app/zephyr/zephyr.signed.bin", "app/zephyr/zephyr.signed.confirmed.bin",
                       "mcuboot/zephyr/zephyr.bin"):
            with self.subTest(output=output):
                self.assertEqual(1, self.build("board", BOARD_OPTIONS, FAKE_SKIP=output).returncode)

    def test_the_signed_build_fails_when_the_signature_does_not_verify(self):
        self.assertEqual(1, self.build("board", BOARD_OPTIONS, FAKE_VERIFY="1").returncode)

    def test_the_signed_build_writes_and_checks_the_sbom_of_the_application_image(self):
        # docs/product-release.md runs west spdx on the image folder of a sysbuild build.
        result = self.build("board", BOARD_OPTIONS)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        app = self.fakes.folder / "build" / "signed" / "app"
        self.assertIn(f"west spdx -d {app}\n", result.stdout)
        self.assertIn(f"west spdx -d {app} --spdx-version 3.0 -s {app}/spdx3\n", result.stdout)
        self.assertIn(f"check-spdx-output.py --spdx2 {app}/spdx --spdx3 {app}/spdx3", result.stdout)
        self.assertEqual(1, self.build("board", BOARD_OPTIONS, FAKE_SPDX="1").returncode)

    def test_the_signed_build_needs_mcuboot_in_the_workspace(self):
        (self.fakes.folder / "bootloader" / "mcuboot" / "root-ec-p256.pem").unlink()
        result = self.build("board", BOARD_OPTIONS)
        self.assertEqual(1, result.returncode)
        self.assertIn("crux-boot", result.stderr)


class Script(unittest.TestCase):
    def setUp(self):
        # The commands of the script, without its comment lines.
        self.text = "\n".join(line for line in RUN.read_text().splitlines()
                              if not line.lstrip().startswith("#") or line.startswith("#!"))

    def test_the_script_is_executable_and_strict(self):
        self.assertTrue(os.access(RUN, os.X_OK))
        self.assertTrue(self.text.startswith("#!/usr/bin/env bash\n"))
        self.assertIn("set -euo pipefail", self.text)

    def test_the_workspace_follows_the_joining_steps_with_the_commit_of_the_clone(self):
        self.assertIn("rev-parse HEAD", self.text)
        self.assertIn('cp -R "$repo/templates/product" "$folder/product-x"', self.text)
        self.assertIn('scripts/update-crux-pin.py" --manifest "$folder/product-x/west.yml" --to "$sha"', self.text)
        self.assertIn("west init -l product-x", self.text)
        self.assertLess(self.text.index("update-crux-pin.py"), self.text.index("west init"))
        self.assertLess(self.text.index("git clone"), self.text.index("west update"))
        self.assertIn("checkout --quiet --detach", self.text)

    def workspace_body(self):
        start = self.text.index("make_workspace() {")
        return self.text[start:self.text.index("\n}\n", start)]

    def test_the_project_list_is_checked_before_the_mbed_modules_are_fetched(self):
        # The order of tests/framework/product_integration/run.sh (framework checks, "The workspace
        # manifest"): the copy's manifest switches the group on, so the first update runs with the
        # group off, and nothing of the group is fetched before both checks passed.
        body = self.workspace_body()
        steps = ["west config --local manifest.group-filter -- -crux-secure-management",
                 "update_workspace",
                 "check_mbed_only.py --mode default < list-default.txt",
                 "west config --local --delete manifest.group-filter",
                 "check_mbed_only.py --mode mbed --baseline list-default.txt < list-mbed.txt"]
        positions = [body.index(step) for step in steps]
        self.assertEqual(sorted(positions), positions)
        second_update = body.index("update_workspace", positions[1] + 1)
        self.assertLess(positions[-1], second_update)
        self.assertEqual(2, body.count("update_workspace"))
        self.assertNotIn("west update", body)
        self.assertNotIn("+crux-secure-management", self.text)
        self.assertIn("west update --path-cache \"$CRUX_TEMPLATE_WEST_CACHE\"", self.text)

    def test_the_workspace_checks_the_project_list_the_commit_and_the_copy(self):
        body = self.workspace_body()
        update = body.rindex("update_workspace")
        for needle in ("rev-parse HEAD)\" == \"$sha\"", "west list crux -f '{sha}'",
                       "scripts/framework/check_template.py\" --root \"$folder/product-x/app\"", "pip install"):
            with self.subTest(needle=needle):
                self.assertLess(update, body.index(needle))
        self.assertLess(body.index("--mode mbed"), update)
        for name in ("wolfssl", "wolfssh", "wolfpsa"):
            self.assertIn(name, body)

    def test_it_never_reuses_a_folder_that_it_did_not_make(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = pathlib.Path(directory) / "workspace"
            folder.mkdir()
            (folder / "keep.txt").write_text("not ours")
            result = subprocess.run(["bash", str(RUN), "workspace", str(folder)], capture_output=True, text=True,
                                    env={**os.environ, "CRUX_TEMPLATE_ANY_HOST": "1"})
            self.assertEqual(2, result.returncode, result.stderr)
            self.assertTrue((folder / "keep.txt").is_file())

    def test_a_step_without_a_workspace_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            for step in ("build", "run", "test", "board"):
                with self.subTest(step=step):
                    result = subprocess.run(["bash", str(RUN), step, directory], capture_output=True, text=True,
                                            env={**os.environ, "CRUX_TEMPLATE_ANY_HOST": "1"})
                    self.assertEqual(1, result.returncode, result.stderr)

    def test_usage_errors_exit_2(self):
        for arguments in ([], ["unknown", "/tmp/x"], ["workspace"], ["workspace", ""], ["workspace", "/"],
                          ["build", "//"], ["run", "relative/folder"]):
            with self.subTest(arguments=arguments):
                result = subprocess.run(["bash", str(RUN), *arguments], capture_output=True, text=True,
                                        env={**os.environ, "CRUX_TEMPLATE_ANY_HOST": "1"})
                self.assertEqual(2, result.returncode, result.stderr)

    def test_every_build_uses_the_verified_zephyr_gate(self):
        self.assertEqual(3, self.text.count("west build -p always"))
        self.assertEqual(4, self.text.count("CRUX_REQUIRE_VERIFIED_ZEPHYR=ON"))
        # The signed build is a sysbuild build of the same application for the same board.
        self.assertIn('west build -p always --sysbuild -b "$board" -d "$folder/build/signed" product-x/app', self.text)
        self.assertIn("mimxrt1060_evk@B/mimxrt1062/qspi", self.text)
        self.assertIn("native_sim/native/64", self.text)

    def test_it_needs_linux_for_native_sim(self):
        self.assertIn("uname -s", self.text)


@ci_map.needs_tomllib
class CiChecks(unittest.TestCase):
    def test_the_job_template_runs_the_native_sim_steps_and_the_joining_test_on_every_pull_request(self):
        # ADR-0032 M2: CI builds the starter image on every change, so its checks are in the full
        # tier (and so in the nightly tier too).
        checks = ci_map.checks("framework-template")
        self.assertEqual(["template-workspace", "template-build", "template-run", "template-test",
                          "template-joining-steps"], [c["id"] for c in checks])
        for check in checks:
            with self.subTest(check=check["id"]):
                self.assertNotIn("tiers", check)
        for step in ("workspace", "build", "run", "test"):
            self.assertIn(f'tests/framework/template/run.sh {step} "${{RUNNER_TEMP:-/tmp}}/template"',
                          ci_map.run(f"template-{step}"))
        self.assertIn("CRUX_TEMPLATE_REQUIRE_WEST=1", ci_map.run("template-joining-steps"))
        self.assertIn("test_template_joining", ci_map.run("template-joining-steps"))

    def test_the_board_build_runs_in_the_base_job_after_its_sdk(self):
        ids = ci_map.ids("framework-base")
        self.assertLess(ids.index("base-sdk"), ids.index("template-board-workspace"))
        self.assertEqual(ids.index("template-board-workspace") + 1, ids.index("template-board-build"))
        for check_id in ("template-board-workspace", "template-board-build"):
            with self.subTest(check=check_id):
                self.assertEqual(["nightly"], ci_map.check(check_id).get("tiers"))
        self.assertIn("CRUX_TEMPLATE_WEST_CACHE", ci_map.run("template-board-workspace"))
        self.assertIn('tests/framework/template/run.sh board "${RUNNER_TEMP:-/tmp}/template-reference"',
                      ci_map.run("template-board-build"))
        # Crux's consumer boundary check refuses an include path with a native word after a
        # separator (cmake/CruxConsumerBoundary.cmake), so the workspace folder holds none.
        native = re.compile(r"(^|[/;:=<>_-])(zephyr|boards?|soc|vendor|nxp|cmsis|nrfx|mcux|fsl)"
                            r"([/;:=<>_-]|$)")
        for check_id in ("template-board-workspace", "template-board-build"):
            folder = re.search(r'"\$\{RUNNER_TEMP:-/tmp\}/([^"]+)"', ci_map.run(check_id)).group(1)
            self.assertIsNone(native.search("/" + folder.lower()), (check_id, folder))
        self.assertIn('CRUX_TEMPLATE_BOARD="$BOARD"', ci_map.run("template-board-build"))

    def test_the_template_check_runs_for_every_change_in_the_tooling_job(self):
        # Criterion 48 holds on every pull request: the check reads every text file of the folder,
        # documents included, and needs no workspace, so it runs with the tooling tests.
        check = ci_map.check("template-check")
        self.assertEqual("framework-tooling", check["job"])
        self.assertEqual("always", check["scope"])
        self.assertNotIn("tiers", check)
        self.assertIn("python scripts/framework/check_template.py", check["run"])

    def test_the_job_template_prepares_nothing_outside_its_checks(self):
        self.assertEqual("", ci_map.prepare_branch("framework-template").strip())


if __name__ == "__main__":
    unittest.main()
