# SPDX-License-Identifier: Apache-2.0
"""Checks of the framework's use of Crux's Dev Container: the CI job devcontainer and the pages that describe it.

The framework has no container of its own (test_one_container.py). The CI job devcontainer runs the framework's
checks in the image of Crux's .devcontainer/ through scripts/ci/devcontainer-exec.sh. CI stays the
reference. The tests read files; none of them starts Docker or uses the network.
"""

import pathlib
import re
import unittest

import yaml

import ci_map

ROOT = pathlib.Path(__file__).resolve().parents[3]
DEVCONTAINER = ROOT / ".devcontainer"
WORKFLOWS = ROOT / ".github" / "workflows"
CI = WORKFLOWS / "framework.yml"
WORKFLOW = WORKFLOWS / "framework.yml"
HOST = WORKFLOWS / "host.yml"
TOOLS = ROOT / "scripts" / "ci" / "requirements-tools.txt"
EXEC = "scripts/ci/devcontainer-exec.sh"


def read(path):
    return pathlib.Path(path).read_text()


def ci_job(name):
    return yaml.safe_load(read(CI))["jobs"][name]


def ci_step(job, fragment):
    matches = [step for step in ci_job(job)["steps"] if fragment in step.get("name", "")]
    assert len(matches) == 1, f"{fragment!r} in {job}: {len(matches)} steps"
    return matches[0]


def host_formatter_pin():
    # The one CI pin of clang-format: the Crux job host, which runs the format check of every C file.
    host = yaml.safe_load(read(HOST))["jobs"]["host"]
    steps = [step for step in host["steps"] if step.get("name") == "Install host tools"]
    assert len(steps) == 1, f"Install host tools in host: {len(steps)} steps"
    return re.search(r"clang-format==(\S+)", steps[0]["run"]).group(1)


def norm(text):
    """Collapse whitespace and line continuations so that a command compares by its words."""
    return " ".join(text.replace("\\", " ").split())


def requirement_pins(text):
    return dict(re.findall(r"^([A-Za-z0-9_.-]+)==(\S+)$", text, re.MULTILINE))


class LineEnds(unittest.TestCase):
    """A Windows checkout must not turn the container files into CRLF files (.gitattributes pins LF)."""

    def test_the_container_files_and_the_ci_entry_use_lf_line_endings(self):
        # A J-Link package that a developer put into .devcontainer/jlink/packages/ is a local binary, ignored by Git.
        files = sorted(p for p in DEVCONTAINER.rglob("*") if p.is_file() and p.suffix != ".deb")
        files.append(ROOT / EXEC)
        self.assertIn(DEVCONTAINER / "Dockerfile", files)
        for path in files:
            self.assertNotIn(b"\r", path.read_bytes(), path.name)


class Requirements(unittest.TestCase):
    """The Python tools of the framework's Jenkins jobs, at the versions of the GitHub workflows.

    cmake, ninja and west come from framework.yml; clang-format from the host job of Crux's host.yml.
    """

    @ci_map.needs_workflows
    def test_the_tool_pins_are_those_of_the_ci_jobs(self):
        pins = requirement_pins(read(TOOLS))
        ci_tools = requirement_pins("\n".join(
            re.findall(r"(?:cmake|ninja|west)==\S+", ci_step("base", "Install pinned build tools")["run"])
        ).replace(" ", "\n"))
        self.assertEqual({"cmake", "ninja", "west"}, set(ci_tools))
        for name, version in ci_tools.items():
            self.assertEqual(version, pins.get(name), name)
        self.assertEqual(host_formatter_pin(), pins.get("clang-format"))
        self.assertIn("pyyaml", pins)

    def test_every_line_is_pinned(self):
        for line in read(TOOLS).splitlines():
            if line.strip() and not line.startswith("#"):
                self.assertRegex(line, r"^[A-Za-z0-9_.-]+==\S+$")


class ContainerToolPins(unittest.TestCase):
    """The tools that the container installs (tool_pins of scripts/bootstrap.sh) are those of CI.

    cmake, ninja and west come from framework.yml; clang-format from the host job of Crux's host.yml.
    """

    @ci_map.needs_workflows
    def test_the_bootstrap_pins_are_those_of_the_framework_ci_jobs(self):
        line = re.search(r'^tool_pins="([^"]+)"$', read(ROOT / "scripts" / "bootstrap.sh"), re.MULTILINE)
        self.assertIsNotNone(line)
        pins = requirement_pins(line.group(1).replace(" ", "\n"))
        ci_tools = requirement_pins("\n".join(
            re.findall(r"(?:cmake|ninja|west)==\S+", ci_step("base", "Install pinned build tools")["run"])
        ).replace(" ", "\n"))
        self.assertEqual({"cmake", "ninja", "west"}, set(ci_tools))
        for name, version in ci_tools.items():
            self.assertEqual(version, pins.get(name), name)
        self.assertEqual(host_formatter_pin(), pins.get("clang-format"))


@ci_map.needs_workflows
@ci_map.needs_tomllib
class DevcontainerWorkflow(unittest.TestCase):
    """The devcontainer job of framework.yml runs the checks of the map file job framework-devcontainer."""

    @classmethod
    def setUpClass(cls):
        cls.text = read(WORKFLOW)
        cls.data = yaml.safe_load(cls.text)
        # PyYAML reads the key "on" as the boolean True.
        cls.on = cls.data.get("on", cls.data.get(True))
        cls.job = cls.data["jobs"]["devcontainer"]
        cls.commands = ci_map.commands("framework-devcontainer")

    def test_it_runs_on_the_files_that_decide_the_container_and_by_hand(self):
        # Crux's ci.yml calls it for pull requests, merges and the nightly tier (ADR-0032); a person
        # can still start it by hand. The scope of its job in the map file is its path filter.
        self.assertEqual({"workflow_call", "workflow_dispatch"}, set(self.on))
        paths = ci_map.data()["scopes"]["framework-devcontainer"]
        # west.yml moves Zephyr, and with it the Zephyr requirement files that scripts/bootstrap-zephyr.sh installs.
        self.assertEqual([".devcontainer/**", "scripts/bootstrap.sh", "scripts/bootstrap-zephyr.sh", "west.yml",
                          ".github/workflows/framework.yml", "scripts/ci/**"], paths)

    def test_the_permissions_are_read_only_and_set_once(self):
        self.assertEqual({"contents": "read"}, self.data["permissions"])
        self.assertNotIn("permissions", self.job)

    def test_the_image_build_skips_the_j_link_software(self):
        # The SEGGER download accepts SEGGER's terms of use, so CI does not run it: the script builds the image
        # with CRUX_JLINK=0, as docs/board-jlink-usbipd.md says for automated builds.
        self.assertIn("--build-arg CRUX_JLINK=0", read(ROOT / EXEC))
        self.assertNotIn("CRUX_JLINK", ci_map.job_env("framework-devcontainer"))

    def test_it_uploads_nothing_and_starts_no_hardware_command(self):
        for word in ("upload-artifact", "west flash", "west debug", "JLink", "pyocd", "openocd"):
            self.assertNotIn(word, self.text)
            self.assertNotIn(word, self.commands)

    def test_it_uses_only_the_actions_that_ci_yml_uses(self):
        allowed = set(re.findall(r"uses: (\S+)", read(CI)))
        used = set(re.findall(r"uses: (\S+)", self.text))
        self.assertTrue(used <= allowed, used - allowed)

    def test_every_check_runs_inside_crux_s_container_through_the_script(self):
        for check in ci_map.checks("framework-devcontainer"):
            with self.subTest(check["id"]):
                self.assertIn(f"crux/{EXEC}", check["run"])
                self.assertNotIn("/workspaces/ws", check["run"])
        self.assertNotIn("dev-shell.sh", self.commands)
        self.assertIn("python -m unittest discover -s tests/framework/tooling", self.commands)
        self.assertRegex(self.commands, r"check_boundary\.py --repo crux --crux-root crux(?![-\w])")
        self.assertIn("west twister -p native_sim/native/64 -T crux/tests/framework", self.commands)
        self.assertIn("--inline-logs --clobber-output", self.commands)

    def test_the_twister_step_matches_the_one_of_the_base_job(self):
        run = " ".join(ci_map.command("base-native-sim").replace("\\", " ").split())
        self.assertIn(run, " ".join(self.commands.replace("\\", " ").split()))

    def test_the_product_include_check_runs_the_script_of_this_tree(self):
        # The script is a file of this repository: the container job runs it in place, without a
        # download and without a pinned hash.
        steps = [c for c in ci_map.checks("framework-devcontainer") if "product-include-check" in c["id"]]
        self.assertEqual(1, len(steps))
        self.assertNotIn("CHECK_SHA256", ci_map.job_env("framework-devcontainer"))
        run = steps[0]["run"]
        self.assertNotIn("curl", run)
        self.assertNotIn("sha256sum", run)
        # It runs over the framework's files only (check_include_domains.py --checker).
        self.assertIn("check_include_domains.py", run)
        self.assertIn('--checker "$PWD/templates/product/check_domain_includes.py"', run)

    def test_the_base_steps_after_twister_are_those_of_the_base_job(self):
        board = ci_map.job_env("framework-base")["BOARD"]
        commands = norm(self.commands)
        for check_id in ("base-build", "base-config"):
            run = ci_map.command(check_id).replace('"$BOARD"', f"'{board}'")
            self.assertIn(norm(run), commands, check_id)
        # The output check keeps the file test of base-outputs, without its message naming $BOARD.
        loop = ci_map.command("base-outputs").split("echo \"Built")[0]
        self.assertIn(norm(loop), commands)
        self.assertIn("-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON", self.commands)

    def test_the_mbed_group_is_switched_on_only_after_the_project_list_is_checked(self):
        run = ci_map.run("devcontainer-mbed")
        self.assertLess(run.index("--mode default"), run.index("+crux-secure-management"))
        self.assertLess(run.index("+crux-secure-management"), run.index("--mode mbed --baseline"))
        self.assertLess(run.index("--mode mbed --baseline"), run.index("west update"))
        checks = [c["id"] for c in ci_map.checks("framework-devcontainer")]
        self.assertLess(checks.index("devcontainer-mbed"), checks.index("devcontainer-native-sim"))

    def test_the_host_tests_run_with_the_sanitizers_off_and_on_as_ci_does(self):
        matrix = ci_job("host")["strategy"]["matrix"]["sanitize"]
        self.assertEqual(["OFF", "ON"], matrix)
        for value in matrix:
            self.assertIn(f"-DWORKLOAD_SANITIZE={value}", self.commands)

    def test_the_job_has_a_time_limit_and_the_ubuntu_runner_of_ci(self):
        self.assertEqual("ubuntu-24.04", self.job["runs-on"])
        self.assertIn("timeout-minutes", self.job)

    def test_the_workflow_comment_names_the_container_and_the_script(self):
        self.assertIn(".devcontainer/", self.text)
        self.assertIn(EXEC, self.text)
        for gone in ("pending/devcontainer", "dev-shell.sh"):
            self.assertNotIn(gone, self.text)


class Documentation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.page = read(ROOT / "docs" / "framework" / "getting-started.md")
        cls.readme = read(ROOT / "docs" / "framework" / "repository-readme.md")

    def test_getting_started_sends_the_reader_to_crux_s_dev_container(self):
        self.assertIn("(../getting-started.md)", self.page)
        self.assertIn("`.devcontainer/`", self.page)
        for gone in ("dev-shell.sh", "pending/devcontainer", "framework/bootstrap.sh", "dev-container.md"):
            self.assertNotIn(gone, self.page)

    def test_the_reference_page_of_the_second_container_is_gone(self):
        self.assertFalse((ROOT / "docs" / "framework" / "dev-container.md").exists())

    def test_crux_s_page_on_automated_builds_names_the_framework_job(self):
        page = " ".join(read(ROOT / "docs" / "board-jlink-usbipd.md").split())
        self.assertIn("framework.yml", page)
        self.assertNotIn("No GitHub workflow of this repository builds the Dev Container image", page)

    def test_the_readme_does_not_promise_other_architectures(self):
        line = self.readme[self.readme.index("Supported:"):]
        line = line[:line.index(".")]
        self.assertIn("x86_64", line)
        self.assertNotIn("any host", line)

    @ci_map.needs_workflows
    def test_the_product_include_check_is_not_said_to_predate_the_pin_in_the_workflow(self):
        self.assertNotIn("predates", read(WORKFLOW))

    @ci_map.needs_workflows
    def test_the_product_include_check_comment_names_the_checker_of_this_tree(self):
        # The checker is a file of this repository, so the comment above the check says so
        # instead of naming a pin or a download.
        self.assertNotIn("predates", read(CI))
        text = read(ci_map.MAP)
        self.assertNotIn("predates", text)
        comment = " ".join(
            line.strip().lstrip("#").strip()
            for line in text[: text.index('[[check]]\nid = "product-include-check"')]
            .splitlines()[-6:]
            if line.strip().startswith("#")
        )
        self.assertIn("with the checker of this tree", comment)
        self.assertNotIn("download", comment)


if __name__ == "__main__":
    unittest.main()
