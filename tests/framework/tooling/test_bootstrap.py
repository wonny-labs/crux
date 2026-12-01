# SPDX-License-Identifier: Apache-2.0
"""Checks of scripts/framework/bootstrap.sh, the one entry that the Dev Container runs after it is created.

The script is a dispatcher: CRUX_BOOTSTRAP=host runs the layout check, zephyr runs the workspace setup, all
(the default) runs both in that order. The tests run the real script in a temporary clone against stand-ins
for the two scripts it calls, so nothing here starts Docker, west or the network.
"""

import json
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest
import unittest.mock

ROOT = pathlib.Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "scripts" / "framework" / "bootstrap.sh"


class BootstrapDispatch(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        # The clone as west.yml names it (self: path crux), with the script and the two it calls at their paths.
        self.repo = pathlib.Path(self._tmp.name) / "crux"
        (self.repo / "scripts/framework/pending/devcontainer").mkdir(parents=True)
        self.script = self.repo / "scripts" / "framework" / "bootstrap.sh"
        shutil.copy(SCRIPT, self.script)
        self.log = pathlib.Path(self._tmp.name) / "calls.log"
        for name in ("check-host.sh", "setup.sh"):
            stub = self.repo / "scripts/framework/pending/devcontainer" / name
            stub.write_text(f'#!/usr/bin/env bash\necho "{name}" >> "{self.log}"\n'
                            f'[[ -z "${{STUB_FAIL:-}}" || "{name}" != "$STUB_FAIL" ]] || exit 7\n')

    def run_script(self, value=None, **extra):
        env = {k: v for k, v in os.environ.items() if k != "CRUX_BOOTSTRAP"}
        env.update(extra)
        if value is not None:
            env["CRUX_BOOTSTRAP"] = value
        return subprocess.run(["bash", str(self.script)],
                              capture_output=True, text=True, env=env)

    def hermetic_path(self, *front):
        """A PATH with only the tools the script uses, so that J-Link on the machine cannot show through."""
        tools = pathlib.Path(self._tmp.name) / "tools"
        if not tools.exists():
            tools.mkdir()
            for name in ("bash", "dirname", "cat"):
                os.symlink(shutil.which(name), tools / name)
        return ":".join([*map(str, front), str(tools)])

    def run_script_args(self, *args, **extra):
        env = {k: v for k, v in os.environ.items() if k not in ("CRUX_BOOTSTRAP", "ZEPHYR_SDK_INSTALL_DIR")}
        env["PATH"] = self.hermetic_path()
        env["CRUX_DOCKERENV"] = "/nonexistent"
        env.update(extra)
        return subprocess.run(["bash", str(self.script), *args],
                              capture_output=True, text=True, env=env)

    def calls(self):
        return self.log.read_text().split("\n")[:-1] if self.log.exists() else []

    def test_default_is_all_in_order(self):
        result = self.run_script()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(["check-host.sh", "setup.sh"], self.calls())

    def test_host_runs_only_the_layout_check(self):
        self.assertEqual(0, self.run_script("host").returncode)
        self.assertEqual(["check-host.sh"], self.calls())

    def test_zephyr_runs_only_the_setup(self):
        self.assertEqual(0, self.run_script("zephyr").returncode)
        self.assertEqual(["setup.sh"], self.calls())

    def test_all_runs_both(self):
        self.assertEqual(0, self.run_script("all").returncode)
        self.assertEqual(["check-host.sh", "setup.sh"], self.calls())

    def test_other_value_is_refused_with_status_2_and_runs_nothing(self):
        result = self.run_script("everything")
        self.assertEqual(2, result.returncode)
        self.assertIn("bootstrap: CRUX_BOOTSTRAP must be host, zephyr or all", result.stderr)
        self.assertEqual([], self.calls())

    def test_failed_layout_check_stops_before_the_setup(self):
        result = self.run_script("all", STUB_FAIL="check-host.sh")
        self.assertEqual(7, result.returncode)
        self.assertEqual(["check-host.sh"], self.calls())

    def test_failed_setup_is_reported_with_the_rerun_line(self):
        result = self.run_script("zephyr", STUB_FAIL="setup.sh")
        self.assertEqual(7, result.returncode)
        self.assertIn("rerun: CRUX_BOOTSTRAP=zephyr bash scripts/framework/bootstrap.sh", result.stderr)
        # One line: the failure, the one action (the rerun) and the page to read.
        report = [line for line in result.stderr.splitlines() if line.startswith("bootstrap:")]
        self.assertEqual(["bootstrap: zephyr failed (exit 7); rerun: CRUX_BOOTSTRAP=zephyr bash scripts/framework/bootstrap.sh. "
                          "See docs/framework/troubleshooting.md."], report)

    def test_standard_output_stays_clean(self):
        self.assertEqual("", self.run_script().stdout)

    def test_keep_going_reports_the_failure_and_exits_zero(self):
        result = self.run_script_args("--keep-going", "zephyr", STUB_FAIL="setup.sh")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("rerun: CRUX_BOOTSTRAP=zephyr bash scripts/framework/bootstrap.sh", result.stderr)
        self.assertIn("The Dev Container is usable", result.stderr)

    def test_keep_going_does_not_run_the_setup_after_a_failed_layout_check(self):
        result = self.run_script_args("--keep-going", "all", STUB_FAIL="check-host.sh")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(["check-host.sh"], self.calls())

    def test_a_mode_on_the_command_line_wins_over_the_environment(self):
        self.assertEqual(0, self.run_script_args("host", CRUX_BOOTSTRAP="zephyr").returncode)
        self.assertEqual(["check-host.sh"], self.calls())

    def test_two_modes_or_an_unknown_argument_are_refused(self):
        self.assertEqual(2, self.run_script_args("host", "zephyr").returncode)
        self.assertEqual(2, self.run_script_args("--nope").returncode)
        self.assertEqual([], self.calls())

    def test_the_environment_variable_takes_only_the_three_run_modes(self):
        for value in ("status", "board-host"):
            result = self.run_script(value)
            self.assertEqual(2, result.returncode, value)
            self.assertIn("CRUX_BOOTSTRAP must be host, zephyr or all", result.stderr)
        self.assertEqual([], self.calls())

    def test_the_jlink_status_line_has_the_bootstrap_prefix(self):
        tool = self.repo.parent / "bin"
        tool.mkdir()
        (tool / "JLinkExe").write_text("#!/bin/sh\n")
        (tool / "JLinkExe").chmod(0o755)
        result = self.run_script_args("status", PATH=self.hermetic_path(tool))
        self.assertIn("bootstrap: J-Link software  installed", result.stderr)

    def test_the_status_tests_do_not_depend_on_the_machine_they_run_on(self):
        # Inside the Dev Container the SDK is installed and J-Link may be on PATH; the status of a bare
        # throwaway workspace must not change with that.
        sdk = self.repo.parent / "host-sdk"
        sdk.mkdir()
        (sdk / ".crux-installed").write_text("")
        fake = self.repo.parent / "host-bin"
        fake.mkdir()
        (fake / "JLinkExe").write_text("#!/bin/sh\n")
        (fake / "JLinkExe").chmod(0o755)
        flag = self.repo.parent / "dockerenv"
        flag.write_text("")
        with unittest.mock.patch.dict(os.environ, {"ZEPHYR_SDK_INSTALL_DIR": str(sdk),
                                                   "PATH": f"{fake}:{os.environ['PATH']}"}):
            result = self.run_script_args("status", CRUX_DOCKERENV=str(flag))
        self.assertIn("workspace   not set up", result.stderr)
        self.assertIn("Zephyr SDK  not installed", result.stderr)
        self.assertNotIn("installed (", result.stderr)
        self.assertIn(self.JLINK_NOTICE, result.stderr)

    def test_status_installs_nothing_and_says_what_is_missing(self):
        result = self.run_script_args("status")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual([], self.calls())
        self.assertIn("workspace   not set up", result.stderr)
        self.assertIn("Zephyr SDK  not installed", result.stderr)

    def test_status_says_ok_for_a_workspace_and_an_sdk(self):
        workspace = self.repo.parent
        (workspace / ".west").mkdir()
        (workspace / ".west" / "config").write_text("")
        (workspace / "zephyr").mkdir()
        sdk = workspace / "sdk"
        sdk.mkdir()
        (sdk / ".crux-installed").write_text("")
        result = self.run_script_args("status", ZEPHYR_SDK_INSTALL_DIR=str(sdk))
        self.assertIn("workspace   ok", result.stderr)
        self.assertIn("Zephyr SDK  ok", result.stderr)

    # Approved behaviour change: the notice is one line with the failure, one action and the page
    # step, as in Crux. The overrides and the organisation CA are on that page step.
    JLINK_NOTICE = ("J-Link software is not installed: board flashing and debugging need it. "
                    "See docs/framework/board-bring-up.md, step 3.")

    def test_status_gives_one_line_with_the_page_step_in_a_container_without_the_software(self):
        flag = self.repo.parent / "dockerenv"
        flag.write_text("")
        result = self.run_script_args("status", CRUX_DOCKERENV=str(flag))
        jlink = [line for line in result.stderr.splitlines() if "J-Link" in line]
        self.assertEqual([self.JLINK_NOTICE], jlink)
        self.assertNotIn("scripts/framework/pending/devcontainer/jlink/packages/", result.stderr)

    def test_the_page_step_of_the_notice_has_the_overrides_and_the_organisation_ca(self):
        page = (ROOT / "docs" / "framework" / "board-bring-up.md").read_text()
        start = page.index("## 3. Open the Dev Container with the probe")
        step = " ".join(page[start:page.index("## 4.", start)].split())
        for needle in ("scripts/framework/pending/devcontainer/jlink/packages/", "no option to rebuild without the cache", "curl: (60)",
                       "scripts/framework/pending/devcontainer/certs/", "(../../scripts/framework/pending/devcontainer/certs/README.md)"):
            self.assertIn(needle, step, needle)
        self.assertIn("bash scripts/framework/dev-shell.sh", step)
        self.assertNotIn("Dev Containers: Rebuild", step)
        readme = (ROOT / "scripts/framework/pending/devcontainer" / "certs" / "README.md").read_text()
        self.assertIn("curl: (60)", readme)
        self.assertIn("bash scripts/framework/dev-shell.sh", readme)
        self.assertNotIn("Rebuild Container", readme)
        self.assertNotIn("Reopen in Container", readme)

    def test_board_host_is_refused_in_the_container(self):
        flag = self.repo.parent / "dockerenv"
        flag.write_text("")
        result = self.run_script_args("board-host", CRUX_DOCKERENV=str(flag))
        self.assertEqual(2, result.returncode)
        self.assertIn("not in the Dev Container", result.stderr)

    def test_board_host_without_the_crux_entry_says_the_clone_is_incomplete(self):
        # The Crux entry is part of this clone since the framework moved into crux; nothing fetches it later.
        result = self.run_script_args("board-host")
        self.assertEqual(1, result.returncode)
        self.assertIn(f"{self.repo}/scripts/bootstrap.sh does not exist. Check out the whole crux repository.",
                      result.stderr)
        self.assertIn("See docs/framework/troubleshooting.md.", result.stderr)
        self.assertEqual(1, len(result.stdout.strip().splitlines()) + len(result.stderr.strip().splitlines()))

    def test_board_host_runs_the_step_of_the_crux_entry_of_this_clone(self):
        crux = self.repo / "scripts"
        (crux / "bootstrap.sh").write_text(f'#!/usr/bin/env bash\necho "crux $*" >> "{self.log}"\n')
        result = self.run_script_args("board-host")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(["crux board-host"], self.calls())


class BootstrapWiring(unittest.TestCase):
    def test_script_is_executable_bash_with_spdx(self):
        text = SCRIPT.read_text()
        self.assertTrue(text.startswith("#!/usr/bin/env bash\n# SPDX-License-Identifier: Apache-2.0\n"))
        self.assertIn("set -euo pipefail", text)

    def test_dev_container_runs_it_after_creation(self):
        data = json.loads((ROOT / "scripts/framework/pending/devcontainer" / "devcontainer.json").read_text())
        self.assertEqual("bash scripts/framework/bootstrap.sh --keep-going", data["postCreateCommand"])

    def test_dev_shell_runs_it_before_the_command(self):
        self.assertIn("bash scripts/framework/bootstrap.sh", (ROOT / "scripts" / "framework" / "dev-shell.sh").read_text())


if __name__ == "__main__":
    unittest.main()
