# SPDX-License-Identifier: Apache-2.0
"""Check scripts/ci/jenkins/ci-image.sh, the CI image of the Jenkinsfile (docs/ci.md#ci-image).

The rules held here:

- the image is the ci stage of the Dockerfile (--target ci), built without J-Link,
- the tag is a hash of the image inputs: the tracked files under .devcontainer/ that the build
  reads, the build argument, the target and the organisation CA; a README or devcontainer.json edit keeps it,
- with no registry the image is built on the agent once and reused; nothing is pushed,
- with a registry, prepare pulls the tag or builds it, pushes it only when CRUX_CI_IMAGE_PUSH is 1
  (the Jenkinsfile allows it on the default branch only), records the digest and prints the
  digest reference; ensure pulls and builds on the agent only when the pull fails,
- a forced rebuild builds with --pull --no-cache: no layer cache, and the base reference is checked
  again (the Dockerfile pins it by digest, so the base stays the same), then pushes when allowed,
- the organisation CA file is copied into .devcontainer/certs/ only during the build and removed
  afterwards, also when the build fails; its content is never printed or recorded,
- failures name what failed, one action and the doc link.

The script runs in a temporary Git repository with a stubbed docker command; no Docker is used.
"""
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/ci/jenkins/ci-image.sh"
CA_TEXT = "-----BEGIN CERTIFICATE-----\nTUlJQ0FURVNUQ0VSVA==\n-----END CERTIFICATE-----\n"

# The stub logs its arguments, notes whether the CA file is in the build context during a build,
# and reads its behaviour from the environment.
DOCKER = """\
#!/usr/bin/env python3
import os, sys
args = sys.argv[1:]
ca = os.path.join(os.getcwd(), ".devcontainer/certs/ci-org-ca.crt")
with open(os.environ["STUB_LOG"], "a") as log:
    log.write("docker " + " ".join(args) + "\\n")
    if args[:1] == ["build"]:
        log.write("ca-in-context " + ("yes" if os.path.exists(ca) else "no") + "\\n")
local = os.environ["STUB_LOCAL"]
def present(ref):
    return os.path.exists(local) and ref in open(local).read().split()
if args[:1] == ["build"]:
    code = int(os.environ.get("STUB_BUILD", "0"))
    if code == 0:
        open(local, "a").write(args[args.index("-t") + 1] + "\\n")
    sys.exit(code)
if args[:2] == ["image", "inspect"]:
    ref = args[-1]
    if not present(ref):
        sys.exit(1)
    if "--format" in args:
        fmt = args[args.index("--format") + 1]
        print(os.environ.get("STUB_DIGEST", "") if "RepoDigests" in fmt else "sha256:imageid")
    sys.exit(0)
if args[:1] == ["pull"]:
    code = int(os.environ.get("STUB_PULL", "1"))
    if code == 0:
        open(local, "a").write(args[-1] + "\\n")
    sys.exit(code)
if args[:1] == ["push"]:
    sys.exit(int(os.environ.get("STUB_PUSH", "0")))
if args[:1] == ["run"]:
    tool = args[-1].split()[-1]
    sys.exit(1 if tool in os.environ.get("STUB_MISSING", "").split() else 0)
sys.exit(0)
"""


class Sandbox:
    """A Git repository with the script, the image inputs and a stubbed docker command."""

    def __init__(self, test):
        self.tmp = tempfile.TemporaryDirectory()
        test.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.repo = root / "crux"
        script = self.repo / "scripts/ci/jenkins/ci-image.sh"
        script.parent.mkdir(parents=True)
        shutil.copy(SCRIPT, script)
        files = {
            ".devcontainer/Dockerfile": "FROM scratch\n",
            ".devcontainer/install-org-ca.sh": "#!/bin/sh\n",
            ".devcontainer/devcontainer.json": "{}\n",
            ".devcontainer/certs/README.md": "readme\n",
            ".devcontainer/certs/.gitkeep": "",
            ".devcontainer/jlink/install-jlink.sh": "#!/bin/sh\n",
        }
        for name, text in files.items():
            (self.repo / name).parent.mkdir(parents=True, exist_ok=True)
            (self.repo / name).write_text(text)
        self.git("init", "-q")
        self.commit("inputs")
        self.bin = root / "bin"
        self.bin.mkdir()
        docker = self.bin / "docker"
        docker.write_text(DOCKER)
        docker.chmod(docker.stat().st_mode | stat.S_IEXEC)
        self.log = root / "log"
        self.local = root / "local-images"
        self.ca = root / "secret" / "org-ca.crt"
        self.ca.parent.mkdir()
        self.ca.write_text(CA_TEXT)

    def git(self, *args):
        subprocess.run(["git", "-C", str(self.repo), *args], check=True, capture_output=True,
                       env={**os.environ, "GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@example.com",
                            "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@example.com"})

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-q", "--allow-empty", "-m", message)

    def run(self, *args, **env):
        self.log.write_text("")
        full = {key: value for key, value in os.environ.items()
                if not key.startswith(("CRUX_CI_", "BUILD_"))}
        full.update(PATH=f"{self.bin}:{os.environ['PATH']}", STUB_LOG=str(self.log), STUB_LOCAL=str(self.local))
        full.update(env)
        return subprocess.run(["bash", str(self.repo / "scripts/ci/jenkins/ci-image.sh"), *args],
                              cwd=self.repo, env=full, capture_output=True, text=True)

    def docker_calls(self):
        return [line for line in self.log.read_text().splitlines() if line.startswith("docker ")]


class TagTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def tag(self, **env):
        result = self.box.run("tag", **env)
        self.assertEqual(0, result.returncode, result.stderr)
        return result.stdout.strip()

    def test_the_tag_is_a_hash_of_the_inputs(self):
        tag = self.tag()
        self.assertRegex(tag, r"^crux-ci:ci-[0-9a-f]{20}$")
        self.assertEqual(tag, self.tag())
        self.assertEqual([], self.box.docker_calls())

    def test_an_input_change_changes_the_tag(self):
        before = self.tag()
        (self.box.repo / ".devcontainer/Dockerfile").write_text("FROM scratch\nRUN true\n")
        self.box.commit("dockerfile")
        self.assertNotEqual(before, self.tag())

    def test_documentation_and_editor_settings_keep_the_tag(self):
        before = self.tag()
        (self.box.repo / ".devcontainer/certs/README.md").write_text("changed\n")
        (self.box.repo / ".devcontainer/devcontainer.json").write_text('{"name": "x"}\n')
        self.box.commit("docs")
        self.assertEqual(before, self.tag())

    def test_the_ca_and_the_registry_are_part_of_the_reference(self):
        plain = self.tag()
        with_ca = self.tag(CRUX_CI_ORG_CA_FILE=str(self.box.ca))
        self.assertNotEqual(plain, with_ca)
        self.assertEqual(f"registry.example.com/team/{plain}",
                         self.tag(CRUX_CI_REGISTRY="registry.example.com/team"))
        self.assertEqual(plain.replace("crux-ci:", "other:"), self.tag(CRUX_CI_IMAGE_REPOSITORY="other"))

    def test_bad_arguments_and_settings_are_usage_errors(self):
        for args, env in [((), {}), (("push",), {}), (("tag", "extra"), {}),
                          (("tag",), {"CRUX_CI_REGISTRY": "https://registry.example.com"}),
                          (("tag",), {"CRUX_CI_ORG_CA_FILE": "/no/such/file"})]:
            with self.subTest(args=args, env=env):
                result = self.box.run(*args, **env)
                self.assertEqual(2, result.returncode)
                self.assertIn("docs/ci.md#ci-image", result.stderr)


class LocalImageTest(unittest.TestCase):
    """No registry: build once on the agent, reuse it, push nothing."""

    def setUp(self):
        self.box = Sandbox(self)

    def test_prepare_builds_without_j_link_checks_the_tools_and_records(self):
        tag = self.box.run("tag").stdout.strip()
        result = self.box.run("prepare")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(tag, result.stdout.strip())
        builds = [c for c in self.box.docker_calls() if c.startswith("docker build")]
        self.assertEqual([f"docker build --build-arg CRUX_JLINK=0 --target ci -f .devcontainer/Dockerfile -t {tag} ."], builds)
        self.assertFalse([c for c in self.box.docker_calls() if c.startswith(("docker push", "docker pull"))])
        for tool in ["clang-18", "clang-tidy-18", "llvm-cov-18", "python3", "git", "sonar-scanner"]:
            self.assertIn(f"command -v {tool}", self.box.log.read_text())
        record = (self.box.repo / "build/ci/ci-image.txt").read_text()
        self.assertIn(f"reference={tag}\n", record)
        self.assertIn("source=built\n", record)
        self.assertIn("image-id=sha256:imageid\n", record)
        self.assertIn("digest=\n", record)

    def test_an_image_on_the_agent_is_reused(self):
        self.assertEqual(0, self.box.run("prepare").returncode)
        for command in ["prepare", "ensure"]:
            with self.subTest(command=command):
                result = self.box.run(command)
                self.assertEqual(0, result.returncode, result.stderr)
                self.assertFalse([c for c in self.box.docker_calls() if c.startswith("docker build")])

    def test_ensure_builds_a_missing_image_and_prints_only_the_reference(self):
        tag = self.box.run("tag").stdout.strip()
        result = self.box.run("ensure")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(tag, result.stdout.strip())
        self.assertEqual(1, len([c for c in self.box.docker_calls() if c.startswith("docker build")]))

    def test_a_failed_build_fails_with_a_pointer_to_the_pre_check(self):
        result = self.box.run("prepare", STUB_BUILD="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the CI image did not build", result.stderr)
        self.assertIn("scripts/ci/jenkins/pre-check.sh checks the base image registry, PyPI, GitHub, "
                      "binaries.sonarsource.com and the CA",
                      result.stderr)
        self.assertIn("docs/ci.md#common-errors", result.stderr)

    def test_an_image_without_llvm_cov_fails(self):
        result = self.box.run("prepare", STUB_MISSING="llvm-cov-18")
        self.assertEqual(1, result.returncode)
        self.assertIn("the CI image lacks llvm-cov-18", result.stderr)


class RegistryTest(unittest.TestCase):
    REGISTRY = "registry.example.com/team"
    DIGEST = "registry.example.com/team/crux-ci@sha256:" + "a" * 64

    def setUp(self):
        self.box = Sandbox(self)
        self.tag = self.box.run("tag", CRUX_CI_REGISTRY=self.REGISTRY).stdout.strip()

    def run_with_registry(self, *args, **env):
        return self.box.run(*args, **{"CRUX_CI_REGISTRY": self.REGISTRY, "STUB_DIGEST": self.DIGEST,
                                      "CRUX_CI_IMAGE_PUSH": "1", **env})

    def test_prepare_pulls_an_existing_tag_and_records_its_digest(self):
        result = self.run_with_registry("prepare", STUB_PULL="0")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(self.DIGEST, result.stdout.strip())
        calls = self.box.docker_calls()
        self.assertIn(f"docker pull {self.tag}", calls)
        self.assertFalse([c for c in calls if c.startswith(("docker build", "docker push"))])
        record = (self.box.repo / "build/ci/ci-image.txt").read_text()
        self.assertIn("source=pulled\n", record)
        self.assertIn(f"digest={self.DIGEST}\n", record)

    def test_prepare_builds_and_pushes_a_missing_tag(self):
        result = self.run_with_registry("prepare", STUB_PULL="1")
        self.assertEqual(0, result.returncode, result.stderr)
        calls = self.box.docker_calls()
        self.assertIn(f"docker build --build-arg CRUX_JLINK=0 --target ci -f .devcontainer/Dockerfile -t {self.tag} .", calls)
        self.assertIn(f"docker push {self.tag}", calls)
        self.assertEqual(self.DIGEST, result.stdout.strip())

    def test_without_push_permission_a_missing_tag_is_built_and_not_pushed(self):
        for push in ["0", ""]:
            with self.subTest(push=push):
                result = self.run_with_registry("prepare", STUB_PULL="1", CRUX_CI_IMAGE_PUSH=push)
                self.assertEqual(0, result.returncode, result.stderr)
                self.assertEqual(self.tag, result.stdout.strip())
                self.assertFalse([c for c in self.box.docker_calls() if c.startswith("docker push")])
                record = (self.box.repo / "build/ci/ci-image.txt").read_text()
                self.assertIn("source=built\n", record)
                self.assertIn("pushed=no\n", record)

    def test_a_failed_push_fails(self):
        result = self.run_with_registry("prepare", STUB_PULL="1", STUB_PUSH="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the CI image could not be pushed", result.stderr)
        self.assertIn("docs/ci.md#ci-image", result.stderr)

    def test_a_forced_rebuild_uses_no_cache_and_checks_the_base_then_pushes(self):
        result = self.run_with_registry("prepare", STUB_PULL="0", CRUX_CI_IMAGE_REBUILD="1")
        self.assertEqual(0, result.returncode, result.stderr)
        calls = self.box.docker_calls()
        self.assertIn(f"docker build --pull --no-cache --build-arg CRUX_JLINK=0 --target ci -f .devcontainer/Dockerfile -t {self.tag} .",
                      calls)
        self.assertNotIn(f"docker pull {self.tag}", calls)
        self.assertIn(f"docker push {self.tag}", calls)
        self.assertIn("source=rebuilt\n", (self.box.repo / "build/ci/ci-image.txt").read_text())

    def test_ensure_pulls_the_given_reference_and_never_pushes(self):
        result = self.run_with_registry("ensure", STUB_PULL="0", CRUX_CI_IMAGE=self.DIGEST)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(self.DIGEST, result.stdout.strip())
        self.assertEqual([f"docker pull {self.DIGEST}"], self.box.docker_calls())

    def test_ensure_builds_on_the_agent_when_the_pull_fails(self):
        result = self.run_with_registry("ensure", STUB_PULL="1", CRUX_CI_IMAGE=self.DIGEST)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(self.tag, result.stdout.strip())
        self.assertIn("warning: could not pull", result.stderr)
        self.assertIn("Check CRUX_CI_REGISTRY and the credential in CRUX_CI_REGISTRY_CREDENTIALS", result.stderr)
        self.assertFalse([c for c in self.box.docker_calls() if c.startswith("docker push")])


class OrganisationCaTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)
        self.copy = self.box.repo / ".devcontainer/certs/ci-org-ca.crt"

    def test_the_ca_is_in_the_build_context_only_during_the_build(self):
        result = self.box.run("prepare", CRUX_CI_ORG_CA_FILE=str(self.box.ca))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("ca-in-context yes", self.box.log.read_text())
        self.assertFalse(self.copy.exists())
        self.assertEqual(CA_TEXT, self.box.ca.read_text())  # the credential file is untouched

    def test_the_ca_is_removed_when_the_build_fails(self):
        result = self.box.run("prepare", CRUX_CI_ORG_CA_FILE=str(self.box.ca), STUB_BUILD="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("ca-in-context yes", self.box.log.read_text())
        self.assertFalse(self.copy.exists())

    def test_without_a_ca_setting_nothing_is_copied(self):
        result = self.box.run("prepare")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("ca-in-context no", self.box.log.read_text())

    def test_the_ca_content_is_never_printed_or_recorded(self):
        result = self.box.run("prepare", CRUX_CI_ORG_CA_FILE=str(self.box.ca))
        record = (self.box.repo / "build/ci/ci-image.txt").read_text()
        for text in [result.stdout, result.stderr, record, self.box.log.read_text()]:
            self.assertNotIn("TUlJQ0FURVNUQ0VSVA", text)
            self.assertNotIn(str(self.box.ca), text)
        self.assertIn("organisation-ca=given\n", record)

    def test_an_existing_file_of_the_same_name_is_refused_and_kept(self):
        self.copy.write_text("developer file\n")
        result = self.box.run("prepare", CRUX_CI_ORG_CA_FILE=str(self.box.ca))
        self.assertEqual(1, result.returncode)
        self.assertIn(".devcontainer/certs/ci-org-ca.crt already exists", result.stderr)
        self.assertEqual("developer file\n", self.copy.read_text())
        self.assertFalse([c for c in self.box.docker_calls() if c.startswith("docker build")])


if __name__ == "__main__":
    unittest.main()
