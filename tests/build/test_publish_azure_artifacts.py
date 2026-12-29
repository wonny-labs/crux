# SPDX-License-Identifier: Apache-2.0
"""Check scripts/ci/jenkins/publish-azure-artifacts.sh, the provisional Publish step of the root
Jenkinsfile (docs/ci.md#azure-artifacts).

The rules held here:

- it copies only the allowed files of the build's archive (the JUnit reports build/ci/*.junit.xml and
  the SBOMs) into a fresh package folder, never the check logs, the SonarCloud files or
  build/ci/ci-image.txt, and fails when none is there,
- it sends that folder, with the SHA-256 of each file, as one Universal Package with
  `az artifacts universal publish`, to the
  organisation, feed and package that the settings name, with the project scope only when a project
  is set,
- it downloads each package again and fails when a file differs from what it published,
- the development image is a second package with the same version, published only when its package name
  is set, and only from the files that the image build is allowed to hand on,
- it publishes only from a build of the default branch: a change request or another branch stops it
  before the Azure CLI runs,
- a missing setting stops it before the Azure CLI runs, and the message names the setting, never a
  value,
- the package name follows the Universal Package rules, and the version is valid for Universal
  Packages (lowercase SemVer 2.0 without build metadata), always a development pre-release, names the
  time and the commit, and does not depend on the build number,
- the token reaches the Azure CLI through the environment only, never its command line or the log,
- a missing Azure CLI or azure-devops extension, an empty folder or a failed publish fails,
- failures name what failed, one action and the doc link.

The script runs in a temporary copy with a stub `az` on the PATH; no Azure or Jenkins call is made.
"""
import hashlib
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "scripts/ci/jenkins/publish-azure-artifacts.sh"
TOKEN = "azdo_test_token_value_0123456789"
COMMIT = "0123456789ab0123456789ab0123456789abcdef"
DOC = "docs/ci.md#azure-artifacts"

# Logs each call with its arguments and whether it saw the token; for a publish, also each file of
# the --path folder as it is at that moment. The stub feed keeps each published package, so a download
# returns it.
AZ = """\
#!/usr/bin/env python3
import os, shutil, sys
args = sys.argv[1:]
with open(os.environ["STUB_LOG"], "a") as log:
    log.write("az\\t" + "\\t".join(args) + "\\n")
    log.write("az-token " + ("set" if os.environ.get("AZURE_DEVOPS_EXT_PAT") else "unset") + "\\n")
    if args[:3] == ["artifacts", "universal", "publish"]:
        folder = args[args.index("--path") + 1]
        for top, _, names in os.walk(folder):
            for name in names:
                log.write("file " + os.path.relpath(os.path.join(top, name), folder) + "\\n")
def option(name):
    return args[args.index(name) + 1]
if args[:2] == ["extension", "show"]:
    sys.exit(1 if os.environ.get("STUB_NO_EXTENSION") else 0)
if args[:3] == ["artifacts", "universal", "publish"]:
    if os.environ.get("STUB_PUBLISH_RC"):
        sys.exit(int(os.environ["STUB_PUBLISH_RC"]))
    shutil.copytree(option("--path"), os.path.join(os.environ["STUB_FEED"], option("--name"), option("--version")))
    sys.exit(0)
if args[:3] == ["artifacts", "universal", "download"]:
    if os.environ.get("STUB_DOWNLOAD_RC"):
        sys.exit(int(os.environ["STUB_DOWNLOAD_RC"]))
    shutil.copytree(os.path.join(os.environ["STUB_FEED"], option("--name"), option("--version")), option("--path"),
                    dirs_exist_ok=True)
    changed = os.environ.get("STUB_CHANGED")
    if changed:
        with open(os.path.join(option("--path"), changed), "a") as file:
            file.write("changed")
    sys.exit(0)
sys.exit(3)
"""

# What the build archived (docs/ci.md#archived-files), and what of it the package holds.
ARCHIVE = {
    "build/ci/host.junit.xml": "<testsuites/>\n",
    "build/ci/zephyr-io.junit.xml": "<testsuites/>\n",
    "build/ci/logs/host/format.log": "/home/agent/workspace/crux-ci/...\n",
    "build/ci/sonar/report-task.txt": "dashboardUrl=https://sonarcloud.example/dashboard\n",
    "build/ci/sonar/coverage.xml": "<coverage/>\n",
    "build/ci/ci-image.txt": "registry.example.com/team/crux-ci@sha256:0\n",
    "build/base/spdx/app.spdx": "SPDXVersion: SPDX-2.3\n",
    "build/zephyr/core-product/spdx/zephyr.spdx": "SPDXVersion: SPDX-2.3\n",
    "build/zephyr/core-product/spdx3/sbom.spdx.json": "{}\n",
    "web/crux-web.cdx.json": "{}\n",
}
PACKAGE = sorted(["build/ci/host.junit.xml", "build/ci/zephyr-io.junit.xml", "build/base/spdx/app.spdx",
                  "build/zephyr/core-product/spdx/zephyr.spdx", "build/zephyr/core-product/spdx3/sbom.spdx.json",
                  "web/crux-web.cdx.json"])

# What the image build hands on (scripts/ci/jenkins/build-dev-image.sh).
IMAGES = {"app.signed.bin": "signed\n", "mcuboot.bin": "mcuboot\n", "README.txt": "Never program these images.\n"}

# The time that the stub date gives, and the version it makes.
TIME = "20270104153000"
VERSION = f"1.4.2-dev.{TIME}.g01234567"

SETTINGS = {
    "CRUX_AZURE_ARTIFACTS_ORGANIZATION": "https://dev.azure.com/example-org",
    "CRUX_AZURE_ARTIFACTS_FEED": "example-feed",
    "CRUX_AZURE_ARTIFACTS_PACKAGE": "example-package",
    "AZURE_DEVOPS_EXT_PAT": TOKEN,
    "BRANCH_NAME": "main",
    "BUILD_NUMBER": "57",
    "GIT_COMMIT": COMMIT,
}

# SemVer 2.0 without build metadata, lowercase (the Universal Package version rule).
SEMVER_NO_BUILD = re.compile(
    r"^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)"
    r"(-((0|[1-9]\d*|\d*[a-z-][0-9a-z-]*)(\.(0|[1-9]\d*|\d*[a-z-][0-9a-z-]*))*))?$")


# The system tools that the script and the stub az run. The sandbox PATH holds only links to these
# and the stub az, never a whole system folder: CI runners such as GitHub's ubuntu-24.04 image have a
# real az in /usr/bin.
TOOLS = ("bash", "cp", "dirname", "find", "mkdir", "python3", "rm", "sed", "sha256sum", "sort", "tr", "wc")


def executable(path, text):
    path.write_text(text)
    path.chmod(path.stat().st_mode | stat.S_IEXEC)
    return path


class Sandbox:
    def __init__(self, test, az=True):
        self.tmp = tempfile.TemporaryDirectory()
        test.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.repo = root / "crux"
        target = self.repo / "scripts/ci/jenkins/publish-azure-artifacts.sh"
        target.parent.mkdir(parents=True)
        shutil.copy(SCRIPT, target)
        header = self.repo / "components/base/include/crux/version.h"
        header.parent.mkdir(parents=True)
        header.write_text("#define CRUX_VERSION_MAJOR 1\n#define CRUX_VERSION_MINOR 4\n#define CRUX_VERSION_PATCH 2\n")
        self.archive = self.repo / "build/publish/archive"
        for path, text in ARCHIVE.items():
            (self.archive / path).parent.mkdir(parents=True, exist_ok=True)
            (self.archive / path).write_text(text)
        self.bin = root / "bin"
        self.bin.mkdir()
        for tool in TOOLS:
            found = shutil.which(tool, path="/usr/bin:/bin:/sbin")
            if found is None:
                test.fail(f"{tool} is not in /usr/bin, /bin or /sbin; the sandbox needs it.")
            (self.bin / tool).symlink_to(found)
        if az:
            executable(self.bin / "az", AZ)
        executable(self.bin / "date", '#!/usr/bin/env bash\n[[ "$*" == "-u +%Y%m%d%H%M%S" ]] && printf "%s\\n" "$STUB_TIME"\n')
        self.images = self.repo / "build/publish/images"
        self.images.mkdir(parents=True)
        for path, text in IMAGES.items():
            (self.images / path).write_text(text)
        self.log = root / "log"
        self.feed = root / "feed"

    def run(self, *args, **env):
        self.log.write_text("")
        shutil.rmtree(self.feed, ignore_errors=True)
        full = {key: value for key, value in os.environ.items()
                if not key.startswith(("CRUX_", "AZURE_", "CHANGE_", "BRANCH_", "BUILD_", "GIT_"))}
        # Only the stub folder with its tool links: no real az can be found.
        full.update(PATH=str(self.bin), STUB_LOG=str(self.log), STUB_FEED=str(self.feed), STUB_TIME=TIME)
        full.update(env)
        if not args:
            args = ("build/publish/archive", "build/publish/images")
        return subprocess.run(["bash", "scripts/ci/jenkins/publish-azure-artifacts.sh", *args], cwd=self.repo,
                              env=full, capture_output=True, text=True)

    def configured(self, *args, **env):
        return self.run(*args, **{**SETTINGS, **env})

    def calls(self):
        return [line.split("\t")[1:] for line in self.log.read_text().splitlines() if line.startswith("az\t")]

    def publish_args(self):
        found = [call for call in self.calls() if call[:3] == ["artifacts", "universal", "publish"]]
        return found

    def option(self, name):
        args = self.publish_args()[0]
        return args[args.index(name) + 1]

    def published_files(self):
        return sorted(line[len("file "):] for line in self.log.read_text().splitlines() if line.startswith("file "))


class PublishTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def test_publishes_the_folder_as_one_universal_package_to_a_project_feed(self):
        result = self.box.configured(CRUX_AZURE_ARTIFACTS_PROJECT="example-project")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(1, len(self.box.publish_args()))
        args = self.box.publish_args()[0]
        self.assertEqual("https://dev.azure.com/example-org", self.box.option("--organization"))
        self.assertEqual("example-project", self.box.option("--project"))
        self.assertEqual("project", self.box.option("--scope"))
        self.assertEqual("example-feed", self.box.option("--feed"))
        self.assertEqual("example-package", self.box.option("--name"))
        self.assertEqual("build/publish/package", self.box.option("--path"))
        self.assertIn("--version", args)
        self.assertIn(f"Published example-package {VERSION} to feed example-feed", result.stdout)

    def test_the_package_holds_only_the_junit_reports_and_the_sboms(self):
        # The check logs and the SonarCloud files can carry agent paths and site URLs, and
        # ci-image.txt the registry address: they stay in Jenkins.
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(sorted(PACKAGE + ["SHA256SUMS"]), self.box.published_files())
        self.assertIn("Publishing 7 files", result.stdout)

    def test_a_file_left_in_the_package_folder_is_not_published(self):
        stale = self.box.repo / "build/publish/package/build/ci/logs/old.log"
        stale.parent.mkdir(parents=True)
        stale.write_text("old\n")
        self.box.configured()
        self.assertEqual(sorted(PACKAGE + ["SHA256SUMS"]), self.box.published_files())

    def test_an_organisation_feed_has_no_project(self):
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        args = self.box.publish_args()[0]
        self.assertNotIn("--project", args)
        self.assertEqual("organization", self.box.option("--scope"))

    def test_the_version_is_a_valid_development_version_with_the_time_and_the_commit(self):
        self.box.configured()
        version = self.box.option("--version")
        self.assertEqual(VERSION, version)
        self.assertRegex(version, SEMVER_NO_BUILD)
        self.assertNotIn("+", version)
        self.assertEqual(version, version.lower())
        self.assertIn(COMMIT, self.box.option("--description"))
        # A feed never takes a version twice, not even after its package was deleted, so another
        # build of the same commit gets another version, also when a re-created job counts from 1.
        self.box.configured(STUB_TIME="20270105020000")
        self.assertEqual("1.4.2-dev.20270105020000.g01234567", self.box.option("--version"))

    def test_an_all_digit_commit_prefix_still_gives_a_valid_version(self):
        # A SemVer numeric identifier must not start with 0; the g prefix keeps the commit part
        # alphanumeric.
        self.box.configured(GIT_COMMIT="0123456789" * 4)
        version = self.box.option("--version")
        self.assertEqual(VERSION, version)
        self.assertRegex(version, SEMVER_NO_BUILD)

    def test_the_token_is_never_on_the_command_line_or_printed(self):
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("az-token set", self.box.log.read_text())
        for call in self.box.calls():
            self.assertNotIn(TOKEN, " ".join(call))
        self.assertNotIn(TOKEN, result.stdout + result.stderr)
        self.assertNotIn("set -x", SCRIPT.read_text())


class TrustedBuildTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def test_a_change_request_publishes_nothing(self):
        result = self.box.configured(CHANGE_ID="42", BRANCH_NAME="PR-42")
        self.assertEqual(2, result.returncode)
        self.assertEqual([], self.box.calls())
        self.assertIn("publishes only from a build of the main branch", result.stderr)
        self.assertIn(DOC, result.stderr)

    def test_a_change_request_whose_branch_is_called_main_publishes_nothing(self):
        result = self.box.configured(CHANGE_ID="42")
        self.assertEqual(2, result.returncode)
        self.assertEqual([], self.box.calls())

    def test_another_branch_publishes_nothing(self):
        result = self.box.configured(BRANCH_NAME="feature/x")
        self.assertEqual(2, result.returncode)
        self.assertEqual([], self.box.calls())


class SettingsTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def test_missing_settings_are_named_and_nothing_is_published(self):
        result = self.box.run(BRANCH_NAME="main", BUILD_NUMBER="57", GIT_COMMIT=COMMIT)
        self.assertEqual(2, result.returncode)
        self.assertEqual([], self.box.calls())
        self.assertIn("Azure Artifacts is not set up, so nothing was published. Set CRUX_AZURE_ARTIFACTS_ORGANIZATION "
                      "CRUX_AZURE_ARTIFACTS_FEED CRUX_AZURE_ARTIFACTS_PACKAGE "
                      "AZURE_DEVOPS_EXT_PAT (CRUX_AZURE_ARTIFACTS_CREDENTIALS)", result.stderr)
        self.assertIn(DOC, result.stderr)

    def test_a_missing_token_is_named_without_any_value(self):
        result = self.box.configured(AZURE_DEVOPS_EXT_PAT="")
        self.assertEqual(2, result.returncode)
        self.assertEqual([], self.box.calls())
        self.assertIn("AZURE_DEVOPS_EXT_PAT (CRUX_AZURE_ARTIFACTS_CREDENTIALS)", result.stderr)
        self.assertNotIn("example-org", result.stderr)

    def test_a_package_name_must_follow_the_universal_package_rules(self):
        for name in ["Example-Package", "example--package", "-example", "example.", "example package", "a__b"]:
            with self.subTest(name=name):
                result = self.box.configured(CRUX_AZURE_ARTIFACTS_PACKAGE=name)
                self.assertEqual(2, result.returncode)
                self.assertEqual([], self.box.calls())
                self.assertIn("CRUX_AZURE_ARTIFACTS_PACKAGE", result.stderr)
        for name in ["crux", "crux-ci.files", "a_b-c.d9"]:
            with self.subTest(name=name):
                self.assertEqual(0, self.box.configured(CRUX_AZURE_ARTIFACTS_PACKAGE=name).returncode)

    def test_the_organisation_is_an_azure_devops_services_url(self):
        # The token goes to this address, so another host is refused before the Azure CLI runs.
        for url in ["example-org", "http://dev.azure.com/example-org", "https://dev.azure.com/",
                    "https://example.com/example-org", "https://dev.azure.com.example.com/example-org",
                    "https://dev.azure.com@example.com/example-org", "https://example.com/.visualstudio.com",
                    "https://dev.azure.com/example-org/example-project", "https://visualstudio.com"]:
            with self.subTest(url=url):
                result = self.box.configured(CRUX_AZURE_ARTIFACTS_ORGANIZATION=url)
                self.assertEqual(2, result.returncode)
                self.assertIn("CRUX_AZURE_ARTIFACTS_ORGANIZATION", result.stderr)
                self.assertEqual([], self.box.calls())
        for url in ["https://dev.azure.com/example-org", "https://dev.azure.com/Example-Org9/",
                    "https://example-org.visualstudio.com", "https://example-org.visualstudio.com/"]:
            with self.subTest(url=url):
                result = self.box.configured(CRUX_AZURE_ARTIFACTS_ORGANIZATION=url)
                self.assertEqual(0, result.returncode, result.stderr)

    def test_the_script_names_its_licence(self):
        self.assertEqual("# SPDX-License-Identifier: Apache-2.0", SCRIPT.read_text().splitlines()[1])

    def test_the_build_values_from_jenkins_are_checked(self):
        for env in [{"BUILD_NUMBER": ""}, {"BUILD_NUMBER": "07"}, {"GIT_COMMIT": "abc"},
                    {"GIT_COMMIT": COMMIT.upper()}, {"STUB_TIME": "today"}]:
            with self.subTest(env=env):
                result = self.box.configured(**env)
                self.assertEqual(2, result.returncode)
                self.assertEqual([], self.box.calls())
                self.assertIn(DOC, result.stderr)

    def test_usage(self):
        for args in [(), ("a",), ("a", "b", "c")]:
            with self.subTest(args=args):
                result = subprocess.run(["bash", str(SCRIPT), *args], capture_output=True, text=True,
                                        env={**SETTINGS, "PATH": "/usr/bin:/bin"})
                self.assertEqual(2, result.returncode)
                self.assertIn("Usage:", result.stderr)


class CheckAfterPublishTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def test_the_package_lists_the_sha256_of_each_file(self):
        self.assertEqual(0, self.box.configured().returncode)
        sums = (self.box.feed / "example-package" / VERSION / "SHA256SUMS").read_text().splitlines()
        self.assertEqual([f"{hashlib.sha256(ARCHIVE[path].encode()).hexdigest()}  ./{path}" for path in PACKAGE],
                         [line.replace(" *", "  ") for line in sums])

    def test_the_package_is_downloaded_from_the_same_feed(self):
        result = self.box.configured(CRUX_AZURE_ARTIFACTS_PROJECT="example-project")
        self.assertEqual(0, result.returncode, result.stderr)
        call = [c for c in self.box.calls() if c[:3] == ["artifacts", "universal", "download"]][0]
        for name, value in {"--organization": "https://dev.azure.com/example-org", "--project": "example-project",
                            "--scope": "project", "--feed": "example-feed", "--name": "example-package",
                            "--version": VERSION}.items():
            with self.subTest(name=name):
                self.assertEqual(value, call[call.index(name) + 1])

    def test_a_downloaded_file_that_differs_fails(self):
        result = self.box.configured(STUB_CHANGED="web/crux-web.cdx.json")
        self.assertEqual(1, result.returncode)
        self.assertIn("differs from what this build published", result.stderr)
        self.assertIn(DOC, result.stderr)
        self.assertNotIn("Published", result.stdout)

    def test_a_failed_download_fails(self):
        result = self.box.configured(STUB_DOWNLOAD_RC="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("could not be downloaded again", result.stderr)
        self.assertNotIn("Published", result.stdout)


class ImagePackageTest(unittest.TestCase):
    def setUp(self):
        self.box = Sandbox(self)

    def with_images(self, **env):
        return self.box.configured(CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE="example-image", **env)

    def test_no_image_is_published_without_its_package_name(self):
        result = self.box.configured()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(["example-package"], [path.name for path in self.box.feed.iterdir()])

    def test_the_images_are_a_second_package_with_the_same_version(self):
        result = self.with_images()
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(2, len(self.box.publish_args()))
        folder = self.box.feed / "example-image" / VERSION
        self.assertEqual(sorted([*IMAGES, "SHA256SUMS"]), sorted(path.name for path in folder.iterdir()))
        self.assertIn(f"Published example-image {VERSION} to feed example-feed", result.stdout)

    def test_no_other_file_of_the_image_folder_is_published(self):
        # A key, an ELF or a map never leaves the build with the images.
        for name in ["key.pem", "zephyr.elf", "zephyr.map"]:
            (self.box.images / name).write_text("x\n")
        self.assertEqual(0, self.with_images().returncode)
        folder = self.box.feed / "example-image" / VERSION
        self.assertEqual(sorted([*IMAGES, "SHA256SUMS"]), sorted(path.name for path in folder.iterdir()))

    def test_a_missing_image_file_stops_it_before_any_publish(self):
        for name in IMAGES:
            with self.subTest(name=name):
                box = Sandbox(self)
                (box.images / name).unlink()
                result = box.configured(CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE="example-image")
                self.assertEqual(1, result.returncode)
                self.assertIn(f"build/publish/images holds no {name}", result.stderr)
                self.assertIn(DOC, result.stderr)
                self.assertEqual([], box.publish_args())

    def test_the_image_package_name_is_valid_and_its_own(self):
        for name in ["Example-Image", "example-package"]:
            with self.subTest(name=name):
                result = self.box.configured(CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE=name)
                self.assertEqual(2, result.returncode)
                self.assertIn("CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE", result.stderr)
                self.assertEqual([], self.box.calls())


class FailureTest(unittest.TestCase):
    def test_a_missing_azure_cli_fails(self):
        box = Sandbox(self, az=False)
        result = box.configured()
        self.assertEqual(1, result.returncode)
        self.assertIn("error: this agent has no Azure CLI (az).", result.stderr)
        self.assertIn(DOC, result.stderr)

    def test_a_missing_extension_fails_before_the_publish(self):
        box = Sandbox(self)
        result = box.configured(STUB_NO_EXTENSION="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("azure-devops extension", result.stderr)
        self.assertEqual([], box.publish_args())

    def test_an_archive_without_allowed_files_fails_before_the_publish(self):
        box = Sandbox(self)
        for path in PACKAGE:
            (box.archive / path).unlink()
        result = box.configured()
        self.assertEqual(1, result.returncode)
        self.assertIn("error: nothing to publish: build/publish/archive holds no JUnit report or SBOM.", result.stderr)
        self.assertIn(DOC, result.stderr)
        self.assertEqual([], box.publish_args())

    def test_a_missing_archive_folder_fails_before_the_publish(self):
        box = Sandbox(self)
        shutil.rmtree(box.archive)
        result = box.configured()
        self.assertEqual(1, result.returncode)
        self.assertIn("nothing to publish", result.stderr)
        self.assertEqual([], box.publish_args())

    def test_a_failed_publish_fails(self):
        box = Sandbox(self)
        result = box.configured(STUB_PUBLISH_RC="1")
        self.assertEqual(1, result.returncode)
        self.assertIn("error: the publish to Azure Artifacts failed with exit status 1.", result.stderr)
        self.assertIn(DOC, result.stderr)
        self.assertNotIn("Published", result.stdout)


if __name__ == "__main__":
    unittest.main()
