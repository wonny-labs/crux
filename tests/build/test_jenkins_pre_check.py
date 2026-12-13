# SPDX-License-Identifier: Apache-2.0
"""Check the Jenkins agent script scripts/ci/jenkins/pre-check.sh.

The rules held here (docs/ci.md#pre-check):

- every target is printed, and only an ok target is reported as ok,
- a required target that is not ok fails the script with what failed, one action and the doc link,
- an optional target only warns, and an empty URL skips it, which fails a required target,
- curl's exit codes map to the cause (DNS, connection, timeout, untrusted certificate),
- a GitHub release download is checked through its redirect, so a blocked download host fails,
- the output never shows a URL's user name or password, or the proxy setting,
- the default hosts are public: an organisation's own hosts come only from settings.

The script runs with stubbed curl, docker and df commands; no network, Docker or Jenkins is used.
"""
import os
from pathlib import Path
import re
import stat
import subprocess
import tempfile
import textwrap
import unittest

REPO = Path(__file__).resolve().parents[2]
PRE_CHECK = REPO / "scripts/ci/jenkins/pre-check.sh"


def with_credentials(url, user, password):
    """The URL with a user name and password in its authority. Made at run time, so that no URL in this file
    holds a password-like literal and secret scanners stay quiet."""
    scheme, rest = url.split("://", 1)
    return scheme + "://" + user + ":" + password + "@" + rest

# Each stub reads its behaviour from the environment and logs its arguments. A curl call that
# follows redirects (-L) answers from STUB_CURL_FOLLOW: exit code, HTTP code and the last URL.
CURL = """\
#!/usr/bin/env python3
import os, sys
url = sys.argv[-1]
host = url.split("://", 1)[-1].split("/", 1)[0].split("@")[-1]
key = "STUB_CURL_" + "".join(c if c.isalnum() else "_" for c in host).upper()
with open(os.environ["STUB_LOG"], "a") as log:
    log.write("curl " + " ".join(sys.argv[1:]) + "\\n")
if "-L" in sys.argv[1:]:
    exit_code, code, final = os.environ.get(
        "STUB_CURL_FOLLOW", "0 206 https://release-assets.githubusercontent.com/asset?sig=SECRET").split(" ")
    sys.stdout.write(code + " " + final)
    sys.exit(int(exit_code))
exit_code, _, code = os.environ.get(key, os.environ.get("STUB_CURL_DEFAULT", "0 200")).partition(" ")
sys.stdout.write(code or "000")
sys.exit(int(exit_code))
"""
DOCKER = """\
#!/usr/bin/env python3
import os, sys
with open(os.environ["STUB_LOG"], "a") as log:
    log.write("docker " + " ".join(sys.argv[1:]) + "\\n")
args = sys.argv[1:]
if args[:1] == ["info"]:
    if os.environ.get("STUB_DOCKER_INFO", "0") != "0":
        sys.exit(1)
    print("27.3.1")
elif args[:2] == ["buildx", "version"]:
    sys.exit(int(os.environ.get("STUB_BUILDX", "0")))
"""
DF = """\
#!/bin/sh
echo "Filesystem 1024-blocks Used Available Capacity Mounted on"
echo "/dev/sda1 999999999 1 ${STUB_DF_KIB:-209715200} 1% /"
"""


class Stubs:
    def __init__(self, test):
        self.dir = tempfile.TemporaryDirectory()
        test.addCleanup(self.dir.cleanup)
        self.bin = Path(self.dir.name) / "bin"
        self.bin.mkdir()
        self.log = Path(self.dir.name) / "log"
        self.log.write_text("")
        for name, text in {"curl": CURL, "docker": DOCKER, "df": DF}.items():
            path = self.bin / name
            path.write_text(text)
            path.chmod(path.stat().st_mode | stat.S_IEXEC)

    def run(self, script, *args, **env):
        base = {key: value for key, value in os.environ.items()
                if not key.startswith(("CRUX_PRECHECK_", "HTTPS_PROXY", "https_proxy", "STUB_"))}
        base.update(PATH=f"{self.bin}{os.pathsep}{base['PATH']}", STUB_LOG=str(self.log), CRUX_PRECHECK_DISK_PATH="/")
        base.update(env)
        return subprocess.run(["bash", str(script), *args], capture_output=True, text=True, env=base,
                              cwd=self.dir.name, timeout=60)


def rows(output):
    """Return {target: status} from the pre-check table."""
    return {m.group(1): m.group(2) for m in re.finditer(r"^  (\w+)\s+(ok|FAIL|warn|skip)\s", output, re.MULTILINE)}


class PreCheckTest(unittest.TestCase):
    def setUp(self):
        self.stubs = Stubs(self)

    def test_everything_reachable_passes_and_lists_every_target(self):
        result = self.stubs.run(PRE_CHECK)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual({name: "ok" for name in
                          ["github", "releases", "bitbucket", "pypi", "registry", "scanner", "sonarcloud", "docker",
                           "disk", "ca"]},
                         rows(result.stdout))
        self.assertIn("Pre-check passed.", result.stdout)

    def test_a_blocked_required_host_fails_with_cause_action_and_link(self):
        result = self.stubs.run(PRE_CHECK, STUB_CURL_GITHUB_COM="7 000")
        self.assertEqual(1, result.returncode)
        self.assertEqual("FAIL", rows(result.stdout)["github"])
        self.assertRegex(result.stderr, r"error: github: cannot connect to github\.com\. Allow github\.com for this agent, "
                                        r"or set CRUX_PRECHECK_GITHUB_URL to your mirror\. See docs/ci\.md#pre-check\.")
        self.assertIn("Pre-check failed: github.", result.stderr)

    def test_curl_exit_codes_name_the_cause(self):
        causes = {"6 000": "cannot resolve github.com", "28 000": "no answer from github.com within 15s",
                  "35 000": "TLS handshake with github.com failed", "5 000": "cannot resolve the proxy",
                  "0 403": "answered HTTP 403; a proxy or firewall may block it",
                  "0 407": "the proxy asks for authentication"}
        for stub, cause in causes.items():
            with self.subTest(stub=stub):
                result = self.stubs.run(PRE_CHECK, STUB_CURL_GITHUB_COM=stub)
                self.assertEqual(1, result.returncode)
                self.assertIn(cause, result.stdout)

    def test_redirects_and_registry_authentication_count_as_reachable(self):
        result = self.stubs.run(PRE_CHECK, STUB_CURL_BITBUCKET_ORG="0 302", STUB_CURL_MCR_MICROSOFT_COM="0 401")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("ok", rows(result.stdout)["bitbucket"])
        self.assertEqual("ok", rows(result.stdout)["registry"])

    def test_an_untrusted_certificate_fails_the_host_and_the_ca(self):
        result = self.stubs.run(PRE_CHECK, STUB_CURL_PYPI_ORG="60 000")
        self.assertEqual(1, result.returncode)
        self.assertEqual("FAIL", rows(result.stdout)["pypi"])
        self.assertEqual("FAIL", rows(result.stdout)["ca"])
        self.assertIn("Add your organisation's root CA to the agent's trust store.", result.stderr)

    def test_curl_checks_certificates(self):
        self.stubs.run(PRE_CHECK)
        calls = [line for line in self.stubs.log.read_text().splitlines() if line.startswith("curl ")]
        self.assertEqual(7, len(calls))
        for call in calls:
            self.assertNotRegex(call, r" (-k|--insecure)\b")
            self.assertIn("--max-time 15", call)

    def test_an_optional_host_only_warns(self):
        result = self.stubs.run(PRE_CHECK, STUB_CURL_SONARCLOUD_IO="7 000", STUB_CURL_BITBUCKET_ORG="6 000")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("warn", rows(result.stdout)["sonarcloud"])
        self.assertEqual("warn", rows(result.stdout)["bitbucket"])

    def test_the_required_set_is_a_setting(self):
        result = self.stubs.run(PRE_CHECK, STUB_CURL_SONARCLOUD_IO="7 000", CRUX_PRECHECK_REQUIRED="sonarcloud")
        self.assertEqual(1, result.returncode)
        self.assertEqual("FAIL", rows(result.stdout)["sonarcloud"])
        result = self.stubs.run(PRE_CHECK, STUB_CURL_GITHUB_COM="7 000", CRUX_PRECHECK_REQUIRED="")
        self.assertEqual(0, result.returncode)
        self.assertEqual("warn", rows(result.stdout)["github"])

    def test_an_empty_url_skips_an_optional_target_and_fails_a_required_one(self):
        result = self.stubs.run(PRE_CHECK, CRUX_PRECHECK_SONAR_URL="")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("skip", rows(result.stdout)["sonarcloud"])
        self.assertNotIn("sonarcloud.io", self.stubs.log.read_text())
        result = self.stubs.run(PRE_CHECK, CRUX_PRECHECK_REGISTRY_URL="")
        self.assertEqual(1, result.returncode)
        self.assertEqual("FAIL", rows(result.stdout)["registry"])
        self.assertIn("Set CRUX_PRECHECK_REGISTRY_URL.", result.stderr)

    def test_organisation_hosts_come_from_settings_and_secrets_never_print(self):
        registry = with_credentials("https://registry.example.com/v2/", "user", "s3cret")
        proxy = with_credentials("http://proxy.example.com:8080", "proxyuser", "proxypass")
        result = self.stubs.run(PRE_CHECK, CRUX_PRECHECK_REGISTRY_URL=registry,
                                CRUX_PRECHECK_BITBUCKET_URL="https://git.example.com/scm/", HTTPS_PROXY=proxy)
        self.assertEqual(0, result.returncode, result.stderr)
        output = result.stdout + result.stderr
        self.assertIn("registry.example.com answered HTTP 200", output)
        self.assertIn("git.example.com answered HTTP 200", output)
        self.assertIn("HTTPS proxy is set", output)
        for secret in ["s3cret", "user:", "proxyuser", "proxypass", "proxy.example.com", "/scm/"]:
            self.assertNotIn(secret, output)

    def test_the_default_hosts_are_public(self):
        defaults = re.findall(r"\$\{CRUX_PRECHECK_\w+_URL-(https://[^}]+)\}", PRE_CHECK.read_text())
        self.assertEqual(["https://github.com",
                          "https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v1.0.1/sha256.sum",
                          "https://bitbucket.org", "https://pypi.org/simple/",
                          "https://mcr.microsoft.com/v2/", "https://binaries.sonarsource.com/",
                          "https://sonarcloud.io"], defaults)

    def test_the_basis_of_the_release_check_cites_its_sources(self):
        text = (REPO / "docs/ci.md").read_text()
        basis = text[text.index("### Basis of the Jenkins choices"):]
        row = next(line for line in basis.splitlines() if line.startswith("| Pre-check of release downloads"))
        self.assertIn("(https://curl.se/docs/manpage.html)", row)
        for option in ["`-L`", "`-r`", "`url_effective`"]:
            self.assertIn(option, row)
        self.assertIn("(https://docs.github.com/en/rest/releases/assets)", row)
        # The date of that run belongs in the pull request: docs/ci.md is a reference page, and
        # tests/build/test_docs_page_types.py refuses dates there.
        self.assertIn("seen in a live run", row)
        self.assertNotRegex(row, r"\b20\d\d\b")

    def test_the_release_check_fetches_the_sdk_of_the_jenkinsfile(self):
        version = re.search(r"SDK_VERSION = '([\d.]+)'", (REPO / "Jenkinsfile").read_text()).group(1)
        self.assertIn(f"/sdk-ng/releases/download/v{version}/sha256.sum}}", PRE_CHECK.read_text())

    def test_a_blocked_release_download_host_fails_and_is_named(self):
        # github.com answers a release download with a redirect to another host, which a proxy can
        # block while github.com itself passes; the jobs download the Zephyr SDK, gitleaks and grype so.
        result = self.stubs.run(PRE_CHECK,
                                STUB_CURL_FOLLOW="6 302 https://release-assets.githubusercontent.com/a?sig=SECRET")
        self.assertEqual(1, result.returncode)
        self.assertEqual("ok", rows(result.stdout)["github"])
        self.assertEqual("FAIL", rows(result.stdout)["releases"])
        self.assertIn("error: releases: cannot resolve release-assets.githubusercontent.com. Check DNS on the agent, "
                      "or set CRUX_PRECHECK_RELEASES_URL to your mirror. See docs/ci.md#pre-check.", result.stderr)
        self.assertNotIn("SECRET", result.stdout + result.stderr)
        self.assertNotIn("sig=", result.stdout + result.stderr)

    def test_the_release_download_must_deliver_bytes(self):
        result = self.stubs.run(PRE_CHECK, STUB_CURL_FOLLOW="0 403 https://release-assets.githubusercontent.com/a")
        self.assertEqual(1, result.returncode)
        self.assertIn("release-assets.githubusercontent.com answered HTTP 403", result.stdout)
        result = self.stubs.run(PRE_CHECK, STUB_CURL_FOLLOW="0 200 https://mirror.example.com/sha256.sum")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("mirror.example.com answered HTTP 200", result.stdout)

    def test_the_release_check_follows_redirects_for_one_byte(self):
        self.stubs.run(PRE_CHECK)
        calls = [line for line in self.stubs.log.read_text().splitlines() if " -L " in line]
        self.assertEqual(1, len(calls))
        self.assertIn(" -r 0-0 ", calls[0])
        self.assertTrue(calls[0].endswith(" https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v1.0.1/"
                                          "sha256.sum"), calls[0])
        result = self.stubs.run(PRE_CHECK, CRUX_PRECHECK_RELEASES_URL="")
        self.assertEqual(1, result.returncode)
        self.assertEqual("FAIL", rows(result.stdout)["releases"])

    def test_the_scanner_download_host_is_required_by_default(self):
        # The ci stage of the Dockerfile downloads the SonarScanner CLI from this host.
        result = self.stubs.run(PRE_CHECK, STUB_CURL_BINARIES_SONARSOURCE_COM="7 000")
        self.assertEqual(1, result.returncode)
        self.assertEqual("FAIL", rows(result.stdout)["scanner"])
        self.assertIn("error: scanner: cannot connect to binaries.sonarsource.com. Allow binaries.sonarsource.com "
                      "for this agent, or set CRUX_PRECHECK_SCANNER_URL to your mirror. See docs/ci.md#pre-check.",
                      result.stderr)
        dockerfile = (REPO / ".devcontainer/Dockerfile").read_text()
        self.assertIn("https://binaries.sonarsource.com/", dockerfile)

    def test_docker_problems_fail(self):
        cases = {"STUB_DOCKER_INFO": "the Docker daemon does not answer this user",
                 "STUB_BUILDX": "has no BuildKit (buildx)"}
        for variable, cause in cases.items():
            with self.subTest(variable=variable):
                result = self.stubs.run(PRE_CHECK, **{variable: "1"})
                self.assertEqual(1, result.returncode)
                self.assertEqual("FAIL", rows(result.stdout)["docker"])
                self.assertIn(cause, result.stderr)

    def test_low_disk_fails_and_the_minimum_is_a_setting(self):
        result = self.stubs.run(PRE_CHECK, STUB_DF_KIB=str(10 * 1024 * 1024))
        self.assertEqual(1, result.returncode)
        self.assertIn("10 GiB free in /, below 50 GiB", result.stdout)
        result = self.stubs.run(PRE_CHECK, STUB_DF_KIB=str(10 * 1024 * 1024), CRUX_PRECHECK_MIN_DISK_GIB="5")
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual("ok", rows(result.stdout)["disk"])

    def test_the_ca_file_must_hold_a_pem_certificate(self):
        folder = Path(self.stubs.dir.name)
        good = folder / "ca.pem"
        good.write_text("-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----\n")
        bad = folder / "ca.der"
        bad.write_bytes(b"\x30\x82\x01\x0a")
        result = self.stubs.run(PRE_CHECK, CRUX_PRECHECK_CA_FILE=str(good))
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn("the CA file holds 1 certificate(s)", result.stdout)
        for path, cause in [(bad, "holds no PEM certificate"), (folder / "missing.pem", "cannot be read")]:
            with self.subTest(path=path.name):
                result = self.stubs.run(PRE_CHECK, CRUX_PRECHECK_CA_FILE=str(path))
                self.assertEqual(1, result.returncode)
                self.assertEqual("FAIL", rows(result.stdout)["ca"])
                self.assertIn(cause, result.stderr)

    def test_bad_settings_and_arguments_are_usage_errors(self):
        self.assertEqual(2, self.stubs.run(PRE_CHECK, "extra").returncode)
        self.assertEqual(2, self.stubs.run(PRE_CHECK, CRUX_PRECHECK_TIMEOUT="ten").returncode)
        help_text = self.stubs.run(PRE_CHECK, "--help")
        self.assertEqual(0, help_text.returncode)
        self.assertIn("CRUX_PRECHECK_REQUIRED", help_text.stdout)


if __name__ == "__main__":
    unittest.main()
