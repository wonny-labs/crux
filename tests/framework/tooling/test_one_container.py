# SPDX-License-Identifier: Apache-2.0
"""Checks of the one Dev Container: Crux's .devcontainer/ is the framework's container too.

The framework has no container, image, set-up entry or command-line wrapper of its own. The board-ready settings
(the USB bus, the device cgroup rule, the J-Link build arguments) are those of .devcontainer/, which Crux's own tests
(tests/build/test_jlink_board_container.py) cover in detail. The CI job devcontainer runs its checks in the image
of that container through scripts/ci/devcontainer-exec.sh, which these tests run against a stand-in for
docker. Nothing here starts Docker, a container or the network.
"""

import json
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
DEVCONTAINER = ROOT / ".devcontainer"
EXEC = ROOT / "scripts" / "ci" / "devcontainer-exec.sh"
FRAMEWORK_MANIFEST = "scripts/ci/west-framework.yml"
REMOVED = ("scripts/framework/pending/devcontainer", "scripts/framework/dev-shell.sh",
           "scripts/framework/bootstrap.sh", "scripts/framework/pending/vscode",
           # The framework's parked Git files: Git reads neither name, and the root files apply.
           "scripts/framework/pending/gitattributes", "scripts/framework/pending/gitignore")


def dockerfile_arg(text, name):
    match = re.search(rf"^ARG {name}=(\S*)$", text, re.MULTILINE)
    return match.group(1) if match else None


def tracked(*paths):
    return subprocess.run(["git", "-C", str(ROOT), "ls-files", "--", *paths],
                          capture_output=True, text=True, check=True).stdout.split()


class OneConfiguration(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = (DEVCONTAINER / "devcontainer.json").read_text()
        cls.data = json.loads(cls.text)
        cls.dockerfile = (DEVCONTAINER / "Dockerfile").read_text()

    def test_the_repository_has_one_dev_container_configuration(self):
        self.assertEqual([".devcontainer/devcontainer.json"],
                         [n for n in tracked() if n.endswith(("devcontainer.json", ".devcontainer.json"))])

    def test_the_second_container_its_entry_scripts_and_parked_editor_files_are_gone(self):
        for path in REMOVED:
            with self.subTest(path=path):
                self.assertFalse((ROOT / path).exists())
                self.assertEqual([], tracked(path))
        self.assertFalse((ROOT / "scripts" / "framework" / "board-shell.sh").exists())

    def test_the_usb_bus_and_the_device_cgroup_rule_are_there_and_nothing_wider(self):
        args = self.data["runArgs"]
        self.assertIn("--device-cgroup-rule=c 189:* rmw", args)
        self.assertIn("/dev/bus/usb:/dev/bus/usb", args)
        for word in ("--privileged", "docker.sock", "host.docker.internal", "--network", "/mnt/c", "--device="):
            self.assertNotIn(word, self.text)

    def test_the_jlink_build_arguments_default_to_auto_with_no_package_and_no_url(self):
        args = self.data["build"]["args"]
        self.assertEqual("auto", args["CRUX_JLINK"])
        for name in ("CRUX_JLINK_DEB", "CRUX_JLINK_DEB_SHA256", "CRUX_JLINK_URL"):
            self.assertEqual("", args[name], name)

    def test_the_dockerfile_installs_jlink_unless_it_is_switched_off_and_leaves_downloads_to_the_script(self):
        self.assertRegex(self.dockerfile, r"(?m)^COPY \.devcontainer/jlink/ ")
        self.assertIn('"$CRUX_JLINK" != 0', self.dockerfile)
        self.assertIn("install-jlink.sh", self.dockerfile)
        self.assertNotRegex(self.dockerfile, r"(?i)\b(curl|wget)\b[^\n]*(http|segger)")
        self.assertNotRegex(self.dockerfile, r"(?m)^ADD ")
        self.assertNotRegex(self.dockerfile, r"(?mi)^ARG\s+\w*proxy")

    def test_the_segger_version_and_checksum_are_pinned_once_in_the_dockerfile(self):
        # A bump changes these two values and nothing else.
        version = dockerfile_arg(self.dockerfile, "CRUX_JLINK_SEGGER_VERSION")
        digest = dockerfile_arg(self.dockerfile, "CRUX_JLINK_SEGGER_SHA256")
        self.assertRegex(version or "", r"^V[0-9]+[a-z]?$")
        self.assertRegex(digest or "", r"^[0-9a-f]{64}$")
        holders = subprocess.run(["git", "-C", str(ROOT), "grep", "-l", "-F", digest],
                                 capture_output=True, text=True, check=False).stdout.split()
        self.assertEqual([".devcontainer/Dockerfile"], holders)
        args = self.data["build"]["args"]
        self.assertNotIn("CRUX_JLINK_SEGGER_VERSION", args)
        self.assertNotIn("CRUX_JLINK_SEGGER_SHA256", args)

    def test_the_name_does_not_claim_a_hardware_result(self):
        self.assertNotIn("tested on hardware", self.data["name"].lower())

    def test_the_framework_manifest_is_a_path_of_the_clone_as_west_config_needs_it(self):
        # manifest.file is relative to the manifest repository (west's configuration reference).
        self.assertTrue((ROOT / FRAMEWORK_MANIFEST).is_file())
        self.assertIn("file: west.yml", (ROOT / FRAMEWORK_MANIFEST).read_text())


class DevcontainerExecRuns(unittest.TestCase):
    """scripts/ci/devcontainer-exec.sh against a stand-in for docker, in a throwaway workspace.

    CI builds the image with CRUX_JLINK=0 and runs the job in it, as docs/board-jlink-usbipd.md says for automated
    builds: devcontainer.json keeps CRUX_JLINK=auto for people, and a start through it would download from SEGGER.
    """

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        base = pathlib.Path(self._tmp.name).resolve()
        # The clone as the CI job checks it out (path: crux), with the script at its path.
        self.repo = base / "ws" / "crux"
        (self.repo / "scripts" / "ci").mkdir(parents=True)
        self.script = self.repo / "scripts" / "ci" / "devcontainer-exec.sh"
        shutil.copy(EXEC, self.script)
        self.bin = base / "bin"
        self.bin.mkdir()
        self.log = base / "docker.log"
        # The arguments of each call, separated by a unit separator.
        docker = self.bin / "docker"
        docker.write_text("#!/usr/bin/env bash\n"
                          f'(IFS=$\'\\x1f\'; printf "%s\\x1e" "$*") >> "{self.log}"\n'
                          'if [ "$1" = build ]; then exit "${FAKE_BUILD_STATUS:-0}"; fi\n'
                          'case " $* " in *" --entrypoint chown "*) exit 0 ;; esac\n'
                          'env | grep -E "^CRUX_GITHUB_TOKEN=" >> "' + str(base / "env.log") + '" || true\n'
                          'exit "${FAKE_RUN_STATUS:-0}"\n')
        docker.chmod(0o755)
        self.env_log = base / "env.log"

    def run_script(self, *args, **env):
        full = {"PATH": f"{self.bin}:/usr/bin:/bin", **env}
        return subprocess.run(["bash", str(self.script), *args], capture_output=True, text=True, env=full,
                              stdin=subprocess.DEVNULL)

    def calls(self):
        # One record per call, ended by a record separator, so that a multi-line argument stays whole.
        records = self.log.read_text().split("\x1e")[:-1] if self.log.exists() else []
        return [record.split("\x1f") for record in records]

    def run_call(self):
        runs = [c for c in self.calls() if c[0] == "run" and "--entrypoint" not in c]
        self.assertEqual(1, len(runs), self.calls())
        return runs[0]

    def setup_text(self):
        run = self.run_call()
        return run[run.index("-c") + 1]

    def test_it_is_an_executable_bash_script_with_the_spdx_line_second(self):
        lines = EXEC.read_text().splitlines()
        self.assertEqual(["#!/usr/bin/env bash", "# SPDX-License-Identifier: Apache-2.0"], lines[:2])
        self.assertTrue(os.access(EXEC, os.X_OK))

    def test_the_owner_of_the_workspace_stays_root_between_checks(self):
        # Each check is a new root container. Giving the files back to the runner's user after one
        # check made git refuse /workspace/zephyr in the next ("dubious ownership", CI run 47219277619),
        # so only the Jenkins job runner gives them back, once, after the last check.
        result = self.run_script("true")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(["build", "run"], [c[0] for c in self.calls()])
        self.assertNotIn("chown", EXEC.read_text().split("set -euo pipefail", 1)[1])

    def test_without_a_command_it_prints_the_usage_and_starts_nothing(self):
        result = self.run_script()
        self.assertEqual(2, result.returncode)
        self.assertIn("Usage:", result.stderr)
        self.assertEqual([], self.calls())

    def test_it_builds_crux_s_image_without_the_j_link_software_from_the_repository_root(self):
        result = self.run_script("west", "--version")
        self.assertEqual(0, result.returncode, result.stderr)
        build = self.calls()[0]
        self.assertEqual(["build", "--platform", "linux/amd64", "--build-arg", "CRUX_JLINK=0",
                          "-f", f"{self.repo}/.devcontainer/Dockerfile", "-t", "crux-dev", str(self.repo)], build)

    def test_it_runs_the_command_in_the_clone_with_the_layout_of_devcontainer_json(self):
        self.run_script("west", "--version")
        run = self.run_call()
        self.assertEqual(["devcontainer-exec", "west", "--version"], run[-3:])
        self.assertIn(f"{self.repo.parent}:/workspace", run)
        self.assertIn("crux-host-cache:/opt/crux-cache", run)
        self.assertEqual("/workspace/crux", run[run.index("-w") + 1])
        config = json.loads((DEVCONTAINER / "devcontainer.json").read_text())
        self.assertIn("source=${localWorkspaceFolder}/..,target=/workspace,type=bind", config["workspaceMount"])
        self.assertIn("source=crux-host-cache,target=/opt/crux-cache,type=volume", config["mounts"])
        # Every fixed variable of containerEnv, with the folder name of the clone filled in.
        for name, value in config["containerEnv"].items():
            if "${localEnv:" in value:
                continue
            with self.subTest(name):
                self.assertIn(f"{name}={value.replace('${localWorkspaceFolderBasename}', 'crux')}", run)

    def test_the_setup_runs_the_crux_bootstrap_then_the_manifest_switch_of_the_tutorial(self):
        self.run_script("true")
        setup = self.setup_text()
        switch = f"west config manifest.file {FRAMEWORK_MANIFEST} </dev/null"
        update = "west update </dev/null"
        self.assertIn("bash scripts/bootstrap.sh zephyr", setup)
        self.assertLess(setup.index("bootstrap.sh zephyr"), setup.index(switch))
        # Two commands, so that set -e stops on either; west update runs in every container, so a failed or
        # interrupted update is repeated by the next check (west skips projects already at their pinned commit).
        self.assertLess(setup.index(switch), setup.index(update))
        self.assertLess(setup.index(update), setup.index('exec "$@"'))
        self.assertNotIn("if [", setup)
        self.assertNotIn("&& west update", setup)

    def test_the_west_calls_cannot_read_a_piped_script(self):
        # The mbed and base checks pipe their script into `bash -s`: only the command may read standard input.
        self.run_script("bash", "-s")
        setup = self.setup_text()
        for line in setup.splitlines():
            if line.lstrip().startswith(("west ", "bash scripts/bootstrap.sh")):
                self.assertIn("</dev/null", line, line)

    def test_zephyr_base_names_the_workspace_zephyr_after_the_setup(self):
        # The framework's real-checkpatch tests (test_check_patch.RealCheckpatch) and Zephyr's tools read
        # ZEPHYR_BASE. It is set after the bootstrap and the manifest update, so that west init and west update in
        # the setup do not see it, and before the command.
        self.run_script("true")
        setup = self.setup_text()
        export = 'export ZEPHYR_BASE="$CRUX_WORKSPACE/zephyr"'
        self.assertIn(export, setup)
        self.assertLess(setup.index("west update </dev/null"), setup.index(export))
        self.assertLess(setup.index(export), setup.index('cd "$CRUX_REPO"'))

    def test_git_trusts_the_runner_s_checkout_in_every_container(self):
        # Each check is a new container whose root user does not own the checkout. Git refuses such a repository
        # unless safe.directory, a protected (global) setting, names it (git-config, safe.directory). The setting
        # of scripts/bootstrap.sh is lost with the container, and its tools step is skipped once done.
        self.run_script("true")
        setup = self.setup_text()
        trust = 'git config --global --add safe.directory "$CRUX_REPO"'
        self.assertIn(trust, setup)
        self.assertLess(setup.index(trust), setup.index("bash scripts/bootstrap.sh zephyr"))

    def test_the_setup_runs_in_the_west_workspace_and_the_command_in_the_clone(self):
        self.run_script("true")
        setup = self.setup_text()
        self.assertLess(setup.index('cd "$CRUX_WORKSPACE"'), setup.index("west config manifest.file"))
        self.assertLess(setup.index('cd "$CRUX_REPO"'), setup.index('exec "$@"'))
        self.assertIn('export PATH="$CRUX_CACHE_DIR/venv/bin:$PATH"', setup)

    def test_the_setup_keeps_the_standard_output_for_the_command(self):
        self.run_script("true")
        setup = self.setup_text()
        self.assertIn("bash scripts/bootstrap.sh zephyr </dev/null >&2", setup)
        for line in setup.splitlines():
            if line.lstrip().startswith("west "):
                self.assertTrue(line.endswith(">&2"), line)

    def test_a_token_reaches_the_sdk_download_by_name_only_and_only_when_it_is_set(self):
        self.run_script("true", GH_TOKEN="secret-value")
        self.assertIn("CRUX_GITHUB_TOKEN", self.run_call())
        self.assertNotIn("secret-value", self.log.read_text())
        self.assertEqual("CRUX_GITHUB_TOKEN=secret-value\n", self.env_log.read_text())
        self.log.unlink()
        self.run_script("true")
        self.assertNotIn("CRUX_GITHUB_TOKEN", self.run_call())
        self.assertIn("CRUX_GITHUB_TOKEN", (ROOT / "scripts" / "bootstrap-zephyr.sh").read_text())

    def test_ci_reaches_the_container_by_name_only_when_it_is_set(self):
        self.run_script("true", CI="true")
        self.assertIn("CI", self.run_call())
        self.log.unlink()
        self.run_script("true")
        self.assertNotIn("CI", self.run_call())

    def test_a_piped_standard_input_reaches_the_command(self):
        # The mbed and base checks pipe a script into `bash -s`; docker run passes standard input only with -i.
        self.run_script("bash", "-s")
        self.assertIn("-i", self.run_call())

    def test_a_failed_image_build_stops_before_the_run(self):
        result = self.run_script("true", FAKE_BUILD_STATUS="1")
        self.assertEqual(1, result.returncode)
        self.assertEqual(["build"], [c[0] for c in self.calls()])

    def test_no_usb_bus_no_privilege_and_no_docker_socket(self):
        # CI starts no board operation (ADR-0007), so the job's container gets no USB bus.
        self.run_script("true")
        run = " ".join(self.run_call())
        for word in ("--privileged", "docker.sock", "/dev/bus/usb", "--device", "--network"):
            self.assertNotIn(word, run)


if __name__ == "__main__":
    unittest.main()


class JenkinsDevcontainerJob(unittest.TestCase):
    """On Jenkins the job runner gives the stage folder back to the agent user after the job's checks,
    so that the stage can delete it; the job's exit status is kept."""

    RUN_JOB = ROOT / "scripts" / "ci" / "jenkins" / "run-job.sh"

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        base = pathlib.Path(self._tmp.name).resolve()
        self.workspace = base / "stage"
        self.repo = self.workspace / "crux"
        (self.repo / "scripts" / "ci" / "jenkins").mkdir(parents=True)
        shutil.copy(self.RUN_JOB, self.repo / "scripts" / "ci" / "jenkins" / "run-job.sh")
        self.log = base / "calls.log"
        tier = self.repo / "scripts" / "ci" / "run-tier.sh"
        tier.write_text("#!/usr/bin/env bash\n"
                        f'echo "run-tier $*" >> "{self.log}"\n'
                        'case " $* " in *" --count "*) echo 1; exit 0 ;; *" --plan "*) exit 0 ;; esac\n'
                        'exit "${FAKE_TIER_STATUS:-0}"\n')
        tier.chmod(0o755)
        self.bin = base / "bin"
        self.bin.mkdir()
        docker = self.bin / "docker"
        docker.write_text(f'#!/usr/bin/env bash\necho "docker $*" >> "{self.log}"\n')
        docker.chmod(0o755)

    def run_job(self, **env):
        full = {"PATH": f"{self.bin}:/usr/bin:/bin", "TIER": "full", **env}
        return subprocess.run(["bash", str(self.repo / "scripts" / "ci" / "jenkins" / "run-job.sh"),
                               "framework-devcontainer"], capture_output=True, text=True, env=full)

    def test_the_files_go_back_to_the_agent_user_after_the_checks(self):
        for status in (0, 3):
            with self.subTest(status=status):
                if self.log.exists():
                    self.log.unlink()
                result = self.run_job(FAKE_TIER_STATUS=str(status))
                self.assertEqual(status, result.returncode, result.stdout + result.stderr)
                calls = self.log.read_text().splitlines()
                self.assertEqual("run-tier full --job framework-devcontainer", calls[-2])
                self.assertEqual(f"docker run --rm -v {self.workspace}:/workspace --entrypoint chown crux-dev "
                                 f"-R {os.getuid()}:{os.getgid()} /workspace", calls[-1])
