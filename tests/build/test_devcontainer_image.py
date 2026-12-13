# SPDX-License-Identifier: Apache-2.0
"""Check the optional prebuilt Dev Container image (docs/getting-started.md#prebuilt-dev-container-image).

The rules held here:

- devcontainer.json names the image in build.cacheFrom from the developer's CRUX_DEVCONTAINER_IMAGE,
  as one string: the Dev Containers CLI skips an empty string, so with nothing set the build is
  the local build of today; an array would pass an empty --cache-from,
- scripts/devcontainer-image.sh builds the same image as devcontainer.json (the dev stage, the
  same platform), with the cache metadata in the image (BUILDKIT_INLINE_CACHE=1) and without
  J-Link (CRUX_JLINK=0), so a published image never carries SEGGER software,
- publish builds without the layer cache and pushes; build only builds,
- any file in .devcontainer/jlink/ other than the files the repository tracks there, such as a
  J-Link package, stops it before any build, whether Git ignores, stages or commits that file,
  because the Dockerfile copies the whole folder into an image layer,
- no registry address is in the repository: the reference comes from CRUX_DEVCONTAINER_IMAGE,
- failures name what failed, one action and the doc link.

The script runs in a temporary Git repository with a stubbed docker command; no Docker is used.
"""
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/devcontainer-image.sh"
DEVCONTAINER = REPO / ".devcontainer/devcontainer.json"
DOC = "docs/getting-started.md#prebuilt-dev-container-image"
IMAGE = "registry.example.com/team/crux-dev:main"
JLINK_FILES = subprocess.run(["git", "-C", str(REPO), "ls-files", "--", ".devcontainer/jlink"],
                             check=True, capture_output=True, text=True).stdout.split()
PACKAGE = "JLink_Linux_V996a_x86_64.deb"

DOCKER = """\
#!/bin/sh
echo "docker $*" >> "$STUB_LOG"
case "$1" in
    build) exit "${STUB_BUILD:-0}" ;;
    push) exit "${STUB_PUSH:-0}" ;;
esac
exit 0
"""


def devcontainer():
    return json.loads(DEVCONTAINER.read_text())


class DevcontainerJsonTest(unittest.TestCase):
    def test_the_prebuilt_image_is_a_cache_source_from_the_developer_setting(self):
        self.assertEqual("${localEnv:CRUX_DEVCONTAINER_IMAGE}", devcontainer()["build"]["cacheFrom"])

    def test_the_local_build_stays_the_definition(self):
        build = devcontainer()["build"]
        self.assertNotIn("image", devcontainer())
        self.assertEqual("Dockerfile", build["dockerfile"])
        self.assertEqual("dev", build["target"])


class Sandbox:
    """A Git repository with the script, the image inputs and a stubbed docker command."""

    def __init__(self, test):
        self.tmp = tempfile.TemporaryDirectory()
        test.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.repo = root / "crux"
        script = self.repo / "scripts/devcontainer-image.sh"
        script.parent.mkdir(parents=True)
        shutil.copy(SCRIPT, script)
        (self.repo / ".devcontainer").mkdir()
        (self.repo / ".devcontainer/Dockerfile").write_text("x\n")
        shutil.copy(DEVCONTAINER, self.repo / ".devcontainer/devcontainer.json")
        # Every file the repository tracks in .devcontainer/jlink/, with its real content, so the
        # .gitignore there ignores a placed package as it does in a clone.
        for name in JLINK_FILES:
            (self.repo / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(REPO / name, self.repo / name)
        self.git = ["git", "-C", str(self.repo), "-c", "user.name=t", "-c", "user.email=t@example.com"]
        subprocess.run([*self.git, "init", "-q"], check=True)
        subprocess.run([*self.git, "add", "-A"], check=True)
        subprocess.run([*self.git, "commit", "-q", "-m", "inputs"], check=True)
        self.bin = root / "bin"
        self.bin.mkdir()
        docker = self.bin / "docker"
        docker.write_text(DOCKER)
        docker.chmod(docker.stat().st_mode | stat.S_IEXEC)
        self.log = root / "log"

    def run(self, *args, **env):
        self.log.write_text("")
        full = {key: value for key, value in os.environ.items() if not key.startswith("CRUX_")}
        full.update(PATH=f"{self.bin}:{os.environ['PATH']}", STUB_LOG=str(self.log))
        full.update(env)
        return subprocess.run(["bash", str(self.repo / "scripts/devcontainer-image.sh"), *args],
                              cwd=self.repo, env=full, capture_output=True, text=True)

    def docker_calls(self):
        return self.log.read_text().splitlines()


class ScriptTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def expected_build(self, *extra):
        config = devcontainer()["build"]
        platform = [option for option in config["options"] if option.startswith("--platform=")]
        self.assertEqual(["--platform=linux/amd64"], platform)
        return " ".join(["docker build", *extra, *platform, "--target", config["target"],
                         "--build-arg", "CRUX_JLINK=0", "--build-arg", "BUILDKIT_INLINE_CACHE=1",
                         "-f", ".devcontainer/Dockerfile", "-t", IMAGE, "."])

    def test_build_builds_the_dev_stage_with_cache_metadata_and_without_j_link(self):
        result = self.box.run("build", CRUX_DEVCONTAINER_IMAGE=IMAGE)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual([self.expected_build()], self.box.docker_calls())

    def test_publish_builds_without_the_layer_cache_then_pushes(self):
        result = self.box.run("publish", CRUX_DEVCONTAINER_IMAGE=IMAGE)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual([self.expected_build("--no-cache"), f"docker push {IMAGE}"], self.box.docker_calls())
        self.assertIn(IMAGE, result.stdout)

    def test_without_an_image_reference_nothing_runs(self):
        for env in [{}, {"CRUX_DEVCONTAINER_IMAGE": ""}]:
            with self.subTest(env=env):
                result = self.box.run("publish", **env)
                self.assertEqual(2, result.returncode)
                self.assertIn("CRUX_DEVCONTAINER_IMAGE", result.stderr)
                self.assertIn(DOC, result.stderr)
                self.assertEqual([], self.box.docker_calls())

    def test_bad_arguments_and_references_are_usage_errors(self):
        for args, image in [((), IMAGE), (("push",), IMAGE), (("build", "extra"), IMAGE),
                            (("build",), "https://registry.example.com/team/crux-dev:main")]:
            with self.subTest(args=args, image=image):
                result = self.box.run(*args, CRUX_DEVCONTAINER_IMAGE=image)
                self.assertEqual(2, result.returncode)
                self.assertIn(DOC, result.stderr)
                self.assertEqual([], self.box.docker_calls())

    def test_the_files_the_repository_tracks_in_the_j_link_folder_build(self):
        # The sandbox holds every tracked file of .devcontainer/jlink/; a file added there in the
        # repository must be added to the script's list too, or this test fails.
        self.assertIn(".devcontainer/jlink/install-jlink.sh", JLINK_FILES)
        result = self.box.run("build", CRUX_DEVCONTAINER_IMAGE=IMAGE)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual([self.expected_build()], self.box.docker_calls())

    def test_the_allowed_list_of_the_script_equals_the_tracked_files(self):
        # Both ways: a tracked file missing from the list would stop every build, and a name in
        # the list that the repository does not track would let a file of that name into the image.
        lists = re.findall(r"^allowed=\(([^)]*)\)$", SCRIPT.read_text(), re.MULTILINE)
        self.assertEqual(1, len(lists), "scripts/devcontainer-image.sh needs one allowed=(...) line")
        allowed = sorted(f".devcontainer/jlink/{name}" for name in lists[0].split())
        self.assertEqual(sorted(JLINK_FILES), allowed)

    def test_any_other_file_in_the_j_link_folder_stops_it_whatever_its_git_state(self):
        # The Dockerfile copies all of .devcontainer/jlink/ into an image layer, so any other file
        # there would be published, also one staged or committed with git add -f.
        for path in [f".devcontainer/jlink/packages/{PACKAGE}", f".devcontainer/jlink/{PACKAGE}",
                     f".devcontainer/jlink/packages/old/{PACKAGE}", ".devcontainer/jlink/.hidden"]:
            for state in ["untracked or ignored", "staged", "committed"]:
                for mode in ["build", "publish"]:
                    with self.subTest(path=path, state=state, mode=mode):
                        box = Sandbox(self)
                        package = box.repo / path
                        package.parent.mkdir(parents=True, exist_ok=True)
                        package.write_text("package\n")
                        if state != "untracked or ignored":
                            subprocess.run([*box.git, "add", "-f", "--", path], check=True)
                        if state == "committed":
                            subprocess.run([*box.git, "commit", "-q", "-m", "package"], check=True)
                        result = box.run(mode, CRUX_DEVCONTAINER_IMAGE=IMAGE)
                        self.assertEqual(1, result.returncode, result.stderr)
                        self.assertIn(path, result.stderr)
                        self.assertIn(DOC, result.stderr)
                        self.assertEqual([], box.docker_calls())
                        self.assertTrue(package.exists())

    def test_a_failed_build_pushes_nothing(self):
        result = self.box.run("publish", CRUX_DEVCONTAINER_IMAGE=IMAGE, STUB_BUILD="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the Dev Container image did not build", result.stderr)
        self.assertFalse([call for call in self.box.docker_calls() if call.startswith("docker push")])

    def test_a_failed_push_fails_and_names_the_login(self):
        result = self.box.run("publish", CRUX_DEVCONTAINER_IMAGE=IMAGE, STUB_PUSH="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: could not push", result.stderr)
        self.assertIn("docker login", result.stderr)
        self.assertIn(DOC, result.stderr)


if __name__ == "__main__":
    unittest.main()
