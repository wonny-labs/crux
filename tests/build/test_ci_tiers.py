# SPDX-License-Identifier: Apache-2.0
"""Check the CI tier selector and runner in scripts/ci (docs/ci.md).

The rules held here:

- the full tier runs exactly the recorded checks, and removing one fails this test,
- a fast run falls back to the full tier whenever the selector is unsure,
- a fast run is never larger than the full run of the same change,
- documentation-only changes skip the checks that read no documentation, as before tiers,
- the tier and the comparison base come from plain environment values of either CI system,
- the runner stops at the first failing check, keeps advisory failures advisory, and writes JUnit.

Only the standard library and git are used.
"""
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import textwrap
import unittest
import xml.etree.ElementTree as ET

REPO = Path(__file__).resolve().parents[2]
TIERS_PATH = REPO / "scripts/ci/tiers.py"
MANIFEST = REPO / "scripts/ci/checks.toml"
WORKFLOWS = REPO / ".github/workflows"
NO_GITHUB = "this copy has no .github/workflows; see docs/ci.md#copies-without-github"


def load_tiers():
    spec = importlib.util.spec_from_file_location("crux_ci_tiers", TIERS_PATH)
    module = importlib.util.module_from_spec(spec)
    sys.modules["crux_ci_tiers"] = module
    spec.loader.exec_module(module)
    return module


tiers = load_tiers()

# The full tier, by job: the job's environment defaults and its checks in run order, each with its
# commands. Every CI step that ran a check before the tiers existed is here; tests/build was split
# into its large cases and the rest, and the eMMC check into its storage and File halves, each
# enabling the Reliance Edge west group itself. A check may move to another job; changing a command
# or removing an id needs an approved change that says so in the pull request.
EXPECTED_FULL = {
    "host": {
        "env": {},
        "checks": [
            ("host-build-and-test", "./scripts/bootstrap-host.sh"),
            ("host-offline", "./scripts/check-host.sh"),
            ("host-sanitizers", "CRUX_HOST_PRESET=host-sanitize ./scripts/check-host.sh"),
            ("access-host", "./scripts/test-access.sh"),
            ("cli-host", "./scripts/test-cli.sh"),
            ("cli-ssh-thread-sanitizer", "./tests/ssh/cli/test-thread-sanitizer.sh"),
            ("credential-host", "./scripts/test-credential.sh"),
            ("security-event-host", "./scripts/test-security-event.sh"),
            ("mgmt-services-host", "./scripts/test-mgmt-services.sh"),
            ("web-host", "./scripts/test-web.sh host"),
            ("portable-execution-host", "./scripts/test-portable-execution.sh --host-only"),
            ("file-consumers", """\
cmake -S tests/file_consumer -B build/file-consumers -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build/file-consumers
ctest --test-dir build/file-consumers --output-on-failure
"""),
            ("file-service-host", "./scripts/test-file-service.sh"),
            ("messaging-host", "./scripts/test-messaging.sh --host-only"),
            ("format", "./scripts/check-format.sh"),
            ("serial-host", "./scripts/test-serial.sh --host-only"),
            ("logging-host", "./scripts/test-logging.sh --host-only"),
            ("system-host", "./scripts/test-system.sh --host-only"),
            ("static-analysis", "./scripts/analyze-host.sh"),
            ("build-boundaries", "./scripts/check-dependencies.sh"),
            ("core-framework-boundary", "python3 scripts/check-core-framework-boundary.py"),
            # Check B-4 reads every file of the repository; it moved here from framework-tooling.
            ("retired-prefix-check", "python scripts/framework/check_retired_prefix.py\n"),
        ],
    },
    "host-build-tests": {
        "env": {},
        "checks": [
            ("build-tests", "CLANG_TIDY=clang-tidy-18 python3 scripts/ci/run_unittests.py -s tests/build --exclude-from scripts/ci/large-tests.txt"),
            ("power-cut-wrapper", "python3 -m unittest discover -s tests/power_cut -v"),
        ],
    },
    "host-build-tests-large": {
        "env": {},
        "checks": [
            ("build-tests-large", "CLANG_TIDY=clang-tidy-18 python3 scripts/ci/run_unittests.py -s tests/build --only-from scripts/ci/large-tests.txt"),
        ],
    },
    "zephyr-emmc": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("emmc-reliance-edge", """\
(cd "$CRUX_WORKSPACE" && west config manifest.group-filter -- +crux-reliance && west update reliance-edge)
CRUX_STORAGE_32BIT=1 scripts/test-storage-emmc.sh
"""),
        ],
    },
    "zephyr-storage": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("patch-style", """\
export ZEPHYR_BASE="$CRUX_WORKSPACE/zephyr"
python3 -m unittest discover -s tests/style -p 'test_patch_style.py' -v
scripts/ci/check-patch-range.sh
"""),
            ("storage-simulators", "scripts/test-storage-simulators.sh"),
            ("security-event-store-native-sim", "scripts/test-security-event-store.sh"),
            ("flash-poc-fault-paths", 'ZEPHYR_BASE="$CRUX_WORKSPACE/zephyr" python3 tests/native/flash_safety/test_driver.py'),
            ("entropy-mcux-trng-model", """\
source scripts/lib/zephyr-tree-modules.sh
revision=dccb09599635bdff17633fa7e9dab014b91dce90
tree="$(mktemp -d)"
trap 'rm -rf "$tree"' EXIT
git clone -q --shared --no-checkout "$CRUX_WORKSPACE/zephyr" "$tree"
crux_git_fetch_missing "$tree" https://github.com/zephyrproject-rtos/zephyr "$revision"
git -C "$tree" checkout -q "$revision" -- drivers/entropy/entropy_mcux_trng.c
ZEPHYR_BASE="$CRUX_WORKSPACE/zephyr" CRUX_ZEPHYR_V4_4_2="$tree" python3 tests/native/entropy_mcux_trng/test_driver.py -v
"""),
            ("emmc-flash-disk-native-sim", "scripts/test-emmc-flash-disk.sh"),
            ("zephyr-time-evkb", 'scripts/test-zephyr-time.sh "$CRUX_BOARD_TARGET"'),
            ("boot-composition-emmc", """\
scripts/test-boot-composition-emmc.sh
venv="$CRUX_WORKSPACE/.hab-tools"
python3 -m venv "$venv"
"$venv/bin/pip" install --disable-pip-version-check -r tests/target/hab-requirements.txt -c tests/target/hab-constraints.txt
build=build/zephyr/boot-composition-emmc
PATH="$venv/bin:$PATH" python3 scripts/check-hab-signing.py "$build/mcuboot.bootable.bin" --medium emmc --mcuboot-config "$build/mcuboot/zephyr/.config"
"""),
        ],
    },
    "zephyr-file": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("file-rt1060-compile", "scripts/test-file-rt1060-compile.sh"),
            ("file-emmc-compile", """\
(cd "$CRUX_WORKSPACE" && west config manifest.group-filter -- +crux-reliance && west update reliance-edge)
scripts/test-file-emmc-compile.sh
"""),
        ],
    },
    "zephyr-smoke": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("zephyr-smoke", "scripts/check-zephyr-smoke.sh"),
            ("execution-candidates", "scripts/test-execution.sh"),
            ("early-time-periodic", "scripts/test-time-periodic.sh"),
            ("rt1170-cross-build", "CRUX_BOARD_TARGET=mimxrt1170_evk@A/mimxrt1176/cm7 scripts/test-integration-probe-rt1170.sh"),
            ("integrated-smoke", "./scripts/test-integrated-smoke.sh"),
            ("product-template", 'scripts/test-product-template.sh "$CRUX_BOARD_TARGET"'),
            ("networking", """\
scripts/bootstrap-networking-tests.sh
scripts/test-networking.sh
"""),
            ("networking-physical-fixture", "scripts/test-networking-physical.sh"),
        ],
    },
    "zephyr-integration": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("integration-probe", "scripts/test-integration-probe.sh"),
            ("reboot-native-sanitizers", "scripts/test-reboot-native.sh"),
            ("time-busy-wait", "scripts/test-time-busy-wait.sh"),
        ],
    },
    "zephyr-runtime": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("portable-execution", "scripts/test-portable-execution.sh"),
            ("messaging", "scripts/test-messaging.sh"),
            ("logging-evkb", "./scripts/test-logging.sh"),
            ("boot-composition", "scripts/test-boot-composition.sh"),
        ],
    },
    "zephyr-system": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("consumer-poc-zephyr", "CRUX_CONSUMER_POC_ZEPHYR_TESTS=1 python3 -m unittest discover -s tests/build -p test_consumer_poc.py -k ConsumerZephyrLevelsTest -v"),
            ("system-evkb", "./scripts/test-system.sh"),
            ("serial-zephyr", "scripts/test-serial.sh"),
        ],
    },
    "zephyr-io": {
        "env": {"CRUX_BOARD_TARGET": "mimxrt1060_evk@B//qspi"},
        "checks": [
            ("cli-zephyr", "scripts/test-cli.sh --zephyr"),
            ("cli-ssh-compile", "tests/ssh/cli/test-compile.sh"),
            ("gpio-zephyr", "scripts/test-gpio.sh"),
            ("i2c-zephyr", "scripts/test-i2c.sh"),
            ("spi-zephyr", "scripts/test-spi.sh"),
            ("web-native", "scripts/test-web.sh native"),
            ("web-assets-native", "scripts/test-web-assets.sh native"),
            ("network-settings-native", "scripts/test-network-settings-native.sh"),
            ("rtt-development", "scripts/test-rtt-development.sh"),
        ],
    },
    "psa-crypto": {
        "env": {},
        "checks": [
            ("tf-psa-crypto-host", "scripts/test-psa-crypto.sh host tf-psa-crypto"),
            ("tf-psa-crypto-native-sim", "scripts/test-psa-crypto.sh zephyr tf-psa-crypto"),
            ("tcp-isn-native-sim", "scripts/test-tcp-isn.sh"),
            ("net-rx-stack-qemu", "scripts/test-net-rx-stack.sh tf-psa-crypto"),
            ("tf-psa-crypto-evkb", "scripts/test-psa-crypto.sh target tf-psa-crypto"),
            ("psa-ports-host", "scripts/test-native-composition.sh host"),
            ("tls-offload-mbed", "scripts/test-tls-offload-probe.sh mbed"),
            ("psa-ports-evkb", "scripts/test-native-composition.sh target-mbed"),
            ("update-agent-native-sim", "scripts/test-update-agent-native.sh"),
            ("update-agent-header-privacy", "scripts/check-update-agent-headers.sh"),
        ],
    },
    "psa-management": {
        "env": {},
        "checks": [
            ("web-evkb-mbedtls", "scripts/test-web.sh target mbedtls"),
            ("management-composition-mbed", "scripts/test-native-composition.sh mbed"),
            ("management-module-mbed", "scripts/test-management-module.sh"),
            ("web-https-mbedtls", "scripts/test-web.sh https mbedtls"),
            ("web-session-native", "scripts/test-web-session.sh native"),
            ("mqtt-publisher", "scripts/test-mqtt-publisher.sh"),
            ("management-image-rt1060-mbed", "scripts/test-management-mbed-rt1060.sh build"),
        ],
    },
    "web-specification": {
        "env": {},
        "checks": [
            ("management-api-lint", "scripts/check-management-api.sh"),
            ("management-api-lint-controls", "python3 -m unittest discover -s tests/management_api -v"),
        ],
    },
    "web-client": {
        "env": {},
        "checks": [
            ("web-client-install", "cd web && npm ci --ignore-scripts --no-audit --no-fund"),
            ("web-client-checks", "cd web && npm run check"),
            ("web-client-audit", "cd web && npm run audit:prod"),
            ("web-client-sbom", "cd web && npm run --silent sbom > crux-web.cdx.json"),
        ],
    },
    "web-browser": {
        "env": {},
        "checks": [
            ("web-browser-install", "cd web && npm ci --ignore-scripts --no-audit --no-fund"),
            ("web-browser-version", "google-chrome --version"),
            ("web-browser-tests", "cd web && npm run test:browser"),
        ],
    },
    "web-angular": {
        "env": {"CRUX_REQUIRE_ANGULAR": "1"},
        "checks": [
            ("angular-sample-build", "cd samples/web/angular && npm ci --ignore-scripts --no-audit --no-fund && npm run build"),
            ("angular-web-tools-install", "cd web && npm ci --ignore-scripts --no-audit --no-fund"),
            ("angular-sample-sources", "cd web && node tools/check-dom.ts ../samples/web/angular/src"),
            ("angular-shared-browser-cases", "cd web && npm run test:angular"),
            ("angular-preact-comparison", """\
cd web
npm run build
node tools/build.ts --entry e2e/fixtures/two-screens.tsx --out build/two-screens
node tools/compare.ts | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
"""),
        ],
    },
    "hab-signing": {
        "env": {},
        "checks": [
            ("hab-spsdk-install", 'venv="${CRUX_CACHE_DIR:-$PWD/../.crux-cache}/hab-tools" && python3 -m venv "$venv" && "$venv/bin/pip" install --disable-pip-version-check -r tests/target/hab-requirements.txt -c tests/target/hab-constraints.txt'),
            ("hab-signing", 'PATH="${CRUX_CACHE_DIR:-$PWD/../.crux-cache}/hab-tools/bin:$PATH" CRUX_REQUIRE_SPSDK=1 python3 -m unittest discover -s tests/build -p test_hab_signing.py -v'),
            ("hab-structure", "python3 -m unittest discover -s tests/build -p test_hab_structure.py -v"),
        ],
    },
    "docs": {
        "env": {},
        "checks": [
            ("lychee-install", "python3 scripts/check_docs.py --install"),
            ("docs-selection-rules", "python3 -m unittest discover -s tests/docs -v"),
            ("docs-links", "python3 scripts/check_docs.py"),
        ],
    },
    # The secret scan reads every tracked file. It is the only check of its job, so no other check
    # can stop it, and it needs no west workspace (it moved here from framework-tooling).
    "secret-scan": {
        "env": {},
        "checks": [
            ("secret-scan", "scripts/ci/secret-scan.sh\n"),
        ],
    },
    # Host coverage joined the full tier with ADR-0009 T11; it was nightly-only before. The gate
    # (ADR-0009 T12) is the one coverage threshold of the repository, Core and the framework.
    "coverage-host": {
        "env": {},
        "checks": [
            ("coverage-host-run", "scripts/coverage-host.sh run"),
            ("coverage-host-report", "scripts/coverage-host.sh report"),
            ("coverage-host-gate", "scripts/coverage-host.sh gate"),
        ],
    },
}
EXPECTED_IDS = {job: [check_id for check_id, _ in spec["checks"]] for job, spec in EXPECTED_FULL.items()}
EXPECTED_NIGHTLY_ONLY = {
    "coverage-native-sim": ["coverage-native-sim-run", "coverage-native-sim-report"],
}
COVERAGE_JOBS = ("coverage-host", "coverage-native-sim")
DOCS_READERS = {"build-tests", "build-tests-large", "lychee-install", "docs-selection-rules", "docs-links",
                "secret-scan", "retired-prefix-check"}


def by_job(checks):
    result = {}
    for check in checks:
        result.setdefault(check.job, []).append(check.id)
    return result


def core(checks):
    """Return the checks of the Crux jobs; tests/framework/tooling/test_ci_tiers.py holds the framework jobs."""
    return [c for c in checks if not c.job.startswith("framework-")]


def ids_of(prefix):
    """Return the ids of the full tier's checks in every job whose name starts with prefix."""
    return {check_id for job, ids in EXPECTED_IDS.items() if job.startswith(prefix) for check_id in ids}


class ManifestTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def plan(self, tier, changed):
        return tiers.plan(self.manifest, tier, changed).checks

    def test_the_full_tier_runs_every_recorded_check_in_order(self):
        self.assertEqual(EXPECTED_IDS, by_job(core(self.plan("full", None))))

    def test_every_check_keeps_its_commands_and_job_environment(self):
        actual = {}
        for check in self.plan("full", None):
            job = actual.setdefault(check.job, {"env": self.manifest.jobs[check.job].get("env", {}), "checks": []})
            job["checks"].append((check.id, check.run))
        for job, spec in EXPECTED_FULL.items():
            with self.subTest(job=job):
                self.assertEqual(spec, actual.get(job))

    def test_the_nightly_tier_adds_only_coverage_to_the_full_tier(self):
        expected = {**EXPECTED_IDS, **EXPECTED_NIGHTLY_ONLY}
        self.assertEqual(expected, by_job(core(self.plan("nightly", None))))

    def test_the_nightly_tier_ignores_the_change(self):
        self.assertEqual(self.plan("nightly", None), self.plan("nightly", ["docs/a.md"]))

    def test_every_fast_component_exists(self):
        for check in self.manifest.checks:
            if isinstance(check.fast, list):
                with self.subTest(check=check.id):
                    self.assertLessEqual(set(check.fast), set(self.manifest.components))

    def test_the_networking_checks_share_one_job_in_order(self):
        # The fixture check reads the Picolibc checkout that the networking check fetches.
        networking = next(c for c in self.manifest.checks if c.id == "networking")
        ids = by_job(self.plan("full", None))[networking.job]
        self.assertLess(ids.index("networking"), ids.index("networking-physical-fixture"))
        self.assertIn("scripts/bootstrap-networking-tests.sh", networking.run)

    def test_the_optional_west_groups_are_enabled_by_the_last_check_of_their_job(self):
        # A check that enables an optional west group changes the workspace for every later check
        # of its runner. scripts/test-boot-composition.sh and scripts/test-boot-composition-emmc.sh enable
        # crux-boot themselves.
        jobs = by_job(self.plan("full", None))
        enabling = [c for c in core(self.manifest.checks)
                    if "manifest.group-filter" in c.run or "scripts/test-boot-composition.sh" in c.run
                    or "scripts/test-boot-composition-emmc.sh" in c.run
                    or "scripts/test-rtt-development.sh" in c.run]
        self.assertEqual({"emmc-reliance-edge", "file-emmc-compile", "boot-composition", "boot-composition-emmc",
                          "rtt-development"},
                         {c.id for c in enabling})
        for check in enabling:
            with self.subTest(check=check.id):
                self.assertEqual(check.id, jobs[check.job][-1])


# The jobs of the framework (framework/, tests/framework, templates/product). They run from the same
# map file and runner as every other job (ADR-0032 follow-up change 4); the prefix keeps their names
# apart from the Crux jobs of the same purpose.
FRAMEWORK_JOBS = [
    "framework-tooling", "framework-pins", "framework-host-OFF", "framework-host-ON", "framework-boundary",
    "framework-patch-style", "framework-minimal", "framework-base", "framework-static",
    "framework-budget-minimal", "framework-budget-base", "framework-devcontainer", "framework-rebuild",
    "framework-release", "framework-product-integration", "framework-template",
]
# The starter image's build, run and test in a workspace of its own (ADR-0032 M2: built by CI on
# every change).
TEMPLATE_CHECKS = ["template-workspace", "template-build", "template-run", "template-test",
                   "template-joining-steps"]
# The boundary checks of ADR-0032 that replace the separate framework repository, and the checks of
# the map file that perform them.
BOUNDARY_CHECKS = {
    "B-1": ["template-check", *TEMPLATE_CHECKS],
    "B-2": ["boundary-check"],
    "B-3": ["core-framework-boundary"],
    "B-4": ["retired-prefix-check"],
}
# The first check of each group above, whose comment in the map file names the rule.
NAMED_IN_MAP = {"template-check", "template-workspace", "boundary-check", "core-framework-boundary",
                "retired-prefix-check"}


def comment_before(text, check_id):
    """Return the comment lines right above the [[check]] line of a check in the map file."""
    lines = text.splitlines()
    index = lines.index(f'id = "{check_id}"') - 1
    assert lines[index] == "[[check]]", check_id
    comment = []
    for line in reversed(lines[:index]):
        if not line.startswith("#"):
            break
        comment.insert(0, line)
    return "\n".join(comment)


class OneMapTest(unittest.TestCase):
    """One map file, one runner and one Jenkins wrapper run every CI job, the framework's included."""

    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def test_there_is_one_map_runner_and_jenkins_wrapper(self):
        names = ("checks.toml", "tiers.py", "run-tier.sh", "run-job.sh", "Jenkinsfile")
        listed = subprocess.run(["git", "-C", str(REPO), "ls-files", "--", *(f":(glob)**/{n}" for n in names)],
                                capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual(["Jenkinsfile", "scripts/ci/checks.toml", "scripts/ci/jenkins/run-job.sh",
                          "scripts/ci/run-tier.sh", "scripts/ci/tiers.py"], sorted(listed))
        self.assertFalse((REPO / "scripts/framework/ci").exists())

    def test_the_framework_jobs_are_jobs_of_the_map_file(self):
        self.assertEqual(FRAMEWORK_JOBS, [job for job in self.manifest.jobs if job.startswith("framework-")])

    def test_every_boundary_check_runs_in_the_full_tier_and_names_its_rule(self):
        text = MANIFEST.read_text()
        full = {c.id for c in tiers.plan(self.manifest, "full", None).checks}
        for rule, ids in BOUNDARY_CHECKS.items():
            for check_id in ids:
                with self.subTest(rule=rule, check=check_id):
                    self.assertIn(check_id, full)
                    if check_id in NAMED_IN_MAP:
                        self.assertIn(f"Check {rule}", comment_before(text, check_id))

    def test_the_starter_image_is_built_and_tested_in_the_pull_request_tier(self):
        full = by_job(tiers.plan(self.manifest, "full", ["templates/product/app/src/app.c"]).checks)
        self.assertEqual(TEMPLATE_CHECKS, full.get("framework-template"))

    def test_a_documentation_change_builds_no_framework_image(self):
        for path in ("docs/framework/glossary.md", "docs/ci.md", "README.md"):
            with self.subTest(path=path):
                jobs = by_job(tiers.plan(self.manifest, "full", [path]).checks)
                self.assertEqual({"framework-tooling"}, {job for job in jobs if job.startswith("framework-")})

    def test_the_secret_scan_runs_alone_in_its_job_for_every_change_and_tier(self):
        # The first failing check stops a job, so a check before the secret scan could hide its
        # result. Its job is not a framework job, so no west workspace is prepared for it.
        for tier in ("fast", "full", "nightly"):
            for changed in (None, [], ["docs/build.md"], ["components/gpio/src/gpio.c"], ["framework/src/startup.c"]):
                with self.subTest(tier=tier, changed=changed):
                    jobs = by_job(tiers.plan(self.manifest, tier, changed).checks)
                    self.assertEqual(["secret-scan"], jobs.get("secret-scan"))
                    self.assertEqual(["secret-scan"], [job for job, ids in jobs.items() if "secret-scan" in ids])
        check = next(c for c in self.manifest.checks if c.id == "secret-scan")
        self.assertFalse(check.run.lstrip().startswith("cd .."))

    def test_the_retired_name_check_runs_after_the_core_boundary_check_in_the_host_job(self):
        ids = by_job(tiers.plan(self.manifest, "full", None).checks)["host"]
        self.assertEqual(["core-framework-boundary", "retired-prefix-check"], ids[-2:])


class FullTierScopeTest(unittest.TestCase):
    """The full tier keeps the path rules that the workflows applied before tiers."""

    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def ids(self, changed, event="change-request"):
        return {c.id for c in core(tiers.plan(self.manifest, "full", changed, event).checks)}

    def test_a_documentation_change_runs_only_the_checks_that_read_documentation(self):
        self.assertEqual(DOCS_READERS, self.ids(["docs/build.md", "tests/README.md"]))

    def test_a_documentation_change_on_a_branch_or_locally_is_documentation_only_too(self):
        for event in ("branch", "local"):
            with self.subTest(event=event):
                self.assertEqual(DOCS_READERS, self.ids(["docs/build.md"], event))

    def test_a_documentation_push_to_the_default_branch_runs_every_host_check(self):
        # The host workflow skipped its checks for documentation in pull requests only; a push to
        # main ran them all. The Zephyr, PSA and web workflows kept their path filters on push.
        ids = self.ids(["docs/build.md", "README.md"], "post-merge")
        self.assertEqual(ids_of("host") | {"lychee-install", "docs-selection-rules", "docs-links", "secret-scan"}, ids)
        self.assertIn("power-cut-wrapper", ids)

    def test_a_dependency_review_record_also_runs_the_psa_crypto_jobs(self):
        ids = self.ids(["docs/dependency-review-mbed-tls-4.1.1.md"])
        self.assertEqual(DOCS_READERS | ids_of("psa-"), ids)

    def test_a_source_change_runs_everything_but_the_web_jobs(self):
        self.assertEqual(ids_of("") - ids_of("web-"), self.ids(["components/gpio/src/gpio.c"]))

    def test_a_web_change_runs_the_web_jobs(self):
        self.assertLessEqual(ids_of("web-client"), self.ids(["web/client/app.tsx"]))

    def test_an_unknown_change_runs_every_full_check(self):
        self.assertEqual(ids_of(""), self.ids(None))

    def test_an_empty_change_runs_every_code_check(self):
        self.assertIn("host-build-and-test", self.ids([]))


class FastTierTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = tiers.load_manifest(MANIFEST)

    def fast(self, changed):
        return tiers.plan(self.manifest, "fast", changed)

    def full(self, changed):
        return tiers.plan(self.manifest, "full", changed)

    def assert_falls_back(self, changed):
        result = self.fast(changed)
        self.assertTrue(result.fallback, f"{changed} must fall back to the full tier")
        self.assertEqual(self.full(changed).checks, result.checks)

    def test_a_framework_source_change_runs_the_coverage_gate_in_the_fast_tier(self):
        # The framework's own gate ran in the fast tier for these changes; the one gate keeps that
        # (ADR-0009 T12).
        for changed in (["framework/src/startup.c"], ["tests/framework/host/test_startup.c"]):
            with self.subTest(changed=changed):
                result = self.fast(changed)
                self.assertFalse(result.fallback)
                ids = [c.id for c in result.checks]
                for check_id in ("coverage-host-run", "coverage-host-report", "coverage-host-gate"):
                    self.assertIn(check_id, ids)

    def test_unsure_changes_fall_back_to_the_full_tier(self):
        cases = [
            ["new_area/source.c"],
            [".github/workflows/host.yml"],
            ["scripts/test-gpio.sh"],
            ["scripts/ci/checks.toml"],
            ["scripts/ci/tiers.py"],
            ["CMakeLists.txt"],
            ["CMakePresets.json"],
            ["cmake/CruxWebRoutes.cmake"],
            ["west.yml"],
            ["patches/zephyr/0001-fix.patch"],
            ["zephyr/Kconfig"],
            ["zephyr/module.yml"],
            ["components/gpio/Kconfig"],
            ["tests/gpio/prj.conf"],
            ["components/time/src/time.c"],
            ["components/thread/include/crux/thread.h"],
            [".clang-tidy"],
            ["Jenkinsfile"],
            [".devcontainer/Dockerfile"],
            ["tools/device_control/device_control.py"],
            ["templates/product/CMakeLists.txt"],
            ["components/gpio/src/a.c", "new_area/b.c"],
        ]
        for changed in cases:
            with self.subTest(changed=changed):
                self.assert_falls_back(changed)

    def test_a_change_touching_many_components_falls_back(self):
        self.assert_falls_back(["components/gpio/a.c", "components/spi/a.c", "components/i2c/a.c",
                                "components/serial/a.c"])

    def test_an_unknown_or_empty_change_falls_back(self):
        self.assert_falls_back(None)
        self.assert_falls_back([])

    def test_one_component_runs_the_quick_checks_and_its_own(self):
        result = self.fast(["components/gpio/src/gpio.c", "docs/gpio-contract.md"])
        self.assertFalse(result.fallback)
        ids = {c.id for c in result.checks}
        self.assertLessEqual({"host-build-and-test", "format", "static-analysis", "build-tests",
                              "zephyr-smoke", "patch-style", "gpio-zephyr", "docs-links"}, ids)
        self.assertNotIn("spi-zephyr", ids)
        self.assertNotIn("emmc-reliance-edge", ids)
        self.assertNotIn("build-tests-large", ids)
        self.assertNotIn("web-client-checks", ids)

    def test_a_fast_run_is_never_larger_than_the_full_run(self):
        for name, patterns in self.manifest.components.items():
            changed = [patterns[0].replace("**", "x/y.c")]
            with self.subTest(component=name):
                fast = self.fast(changed).checks
                full = self.full(changed).checks
                self.assertLessEqual(set(fast), set(full))
                ids = [c.id for c in full]
                self.assertEqual(sorted(ids.index(c.id) for c in fast), [ids.index(c.id) for c in fast])

    def test_every_fast_component_selects_less_than_the_full_tier(self):
        for name, patterns in self.manifest.components.items():
            changed = [patterns[0].replace("**", "x/y.c")]
            with self.subTest(component=name):
                self.assertLess(len(self.fast(changed).checks), len(self.full(changed).checks))

    def test_a_documentation_change_runs_only_the_documentation_readers(self):
        result = self.fast(["docs/build.md"])
        self.assertFalse(result.fallback)
        self.assertEqual(DOCS_READERS - {"build-tests-large"}, {c.id for c in core(result.checks)})

    def test_a_web_client_change_runs_the_web_jobs(self):
        ids = {c.id for c in self.fast(["web/client/app.tsx"]).checks}
        self.assertLessEqual(ids_of("web-browser"), ids)
        self.assertIn("web-assets-native", ids)

    def test_static_analysis_runs_after_every_build_it_reads(self):
        # scripts/analyze-host.sh runs tidy-sources.py --strict on CI, which fails on a listed build
        # without a compile database. A fast run once selected static-analysis without the checks
        # that make the consumer builds.
        producers = {
            "build/linux/debug": "host-build-and-test", "build/linux/sanitize": "host-sanitizers",
            "build/file-consumers": "file-consumers", "build/logging-consumer": "logging-host",
            "build/system-consumer": "system-host", "build/messaging-consumer": "messaging-host",
            "build/serial-consumer": "serial-host", "build/mgmt-services-consumer": "mgmt-services-host",
            "build/thread-only": "portable-execution-host", "build/sync-only": "portable-execution-host",
            "build/execution-firmware-host": "portable-execution-host",
            "build/execution-runtime-host": "portable-execution-host",
        }
        listed = re.findall(r"^build ; (\S+)$", (REPO / "scripts/tidy-sources.conf").read_text(), re.MULTILINE)
        self.assertEqual(set(producers), set(listed))
        changes = [[patterns[0].replace("**", "x/y.c")] for patterns in self.manifest.components.values()]
        for changed in [*changes, None]:
            ids = [c.id for c in self.fast(changed).checks if c.job == "host"]
            if "static-analysis" not in ids:
                continue
            for build, producer in producers.items():
                with self.subTest(changed=changed, build=build):
                    self.assertIn(producer, ids)
                    self.assertLess(ids.index(producer), ids.index("static-analysis"))

    def test_the_fallback_names_its_reason(self):
        self.assertIn("scripts/test-gpio.sh", self.fast(["scripts/test-gpio.sh"]).reason)
        self.assertIn("new_area/source.c", self.fast(["new_area/source.c"]).reason)


class PatternTest(unittest.TestCase):
    def test_patterns_follow_the_workflow_path_filter_rules(self):
        self.assertTrue(tiers.matches("README.md", ["**.md"]))
        self.assertTrue(tiers.matches("docs/a/b.md", ["**.md"]))
        self.assertTrue(tiers.matches("docs/a/b.png", ["docs/**"]))
        self.assertFalse(tiers.matches("docsx/a", ["docs/**"]))
        self.assertTrue(tiers.matches("components/gpio/Kconfig.gpio", ["**/Kconfig*"]))
        self.assertTrue(tiers.matches("Kconfig", ["**/Kconfig*"]))
        self.assertFalse(tiers.matches("components/gpio/src/a.c", ["components/*.c"]))

    def test_a_later_negation_removes_earlier_matches(self):
        psa = ["**", "!docs/**", "!**.md", "docs/dependency-review-*.md"]
        self.assertTrue(tiers.matches("components/a.c", psa))
        self.assertFalse(tiers.matches("docs/build.md", psa))
        self.assertFalse(tiers.matches("README.md", psa))
        self.assertTrue(tiers.matches("docs/dependency-review-x.md", psa))


class ManifestValidationTest(unittest.TestCase):
    BASE = textwrap.dedent("""\
        version = 1
        [selection]
        docs = ["docs/**"]
        escalate = []
        max_components = 3
        [components]
        a = ["a/**"]
        [jobs.one]
        description = "one"
        """)

    def load(self, text):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "checks.toml"
            path.write_text(self.BASE + text)
            return tiers.load_manifest(path)

    def assert_rejected(self, text, words):
        with self.assertRaises(tiers.ManifestError) as caught:
            self.load(text)
        self.assertIn(words, str(caught.exception))

    def test_a_valid_manifest_loads(self):
        manifest = self.load('[[check]]\nid = "x"\njob = "one"\nrun = "true"\nfast = ["a"]\n')
        self.assertEqual(["x"], [c.id for c in manifest.checks])

    def test_mistakes_are_rejected(self):
        cases = [
            ('[[check]]\nid = "x"\njob = "two"\nrun = "true"\n', "unknown job"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\nfast = ["b"]\n', "unknown component"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\n[[check]]\nid = "x"\njob = "one"\nrun = "true"\n',
             "duplicate"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\nfsat = "always"\n', "unknown key"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\nscope = "nowhere"\n', "unknown scope"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\ntiers = ["fast"]\n', "tiers"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\nfast = "sometimes"\n', "fast"),
            ('[[check]]\nid = "x"\njob = "one"\nrun = "true"\ntiers = ["nightly"]\nfast = "always"\n', "fast"),
            ('[jobs.two]\ndescription = "two"\n[[check]]\nid = "x"\njob = "one"\nrun = "true"\n', "no checks"),
        ]
        for text, words in cases:
            with self.subTest(words=words):
                self.assert_rejected(text, words)


def git(directory, *arguments):
    return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                           "-c", "commit.gpgsign=false", "-c", "init.defaultBranch=main", *arguments],
                          cwd=directory, check=True, capture_output=True, text=True).stdout.strip()


def commit(directory, files):
    for name, text in files.items():
        path = directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    git(directory, "add", "-A")
    git(directory, "commit", "-q", "--allow-empty", "-m", "change")
    return git(directory, "rev-parse", "HEAD")


class ChangedFilesTest(unittest.TestCase):
    """The change comes from plain git, as the host workflow computed it before tiers."""

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-tiers-test-")
        self.addCleanup(self.temporary.cleanup)
        root = Path(self.temporary.name)
        origin = root / "origin"
        origin.mkdir()
        git(origin, "init", "-q")
        commit(origin, {"README.md": "a\n", "src/a.c": "int a;\n" * 20})
        self.clone = root / "clone"
        git(root, "clone", "-q", str(origin), str(self.clone))
        git(self.clone, "checkout", "-q", "-b", "topic")
        self.origin = origin
        self.root = root

    def changed(self, base="origin/main", clone=None):
        return tiers.changed_files(clone or self.clone, base)

    def docs_only(self):
        files = self.changed().files
        return files is not None and tiers.is_docs_only(files, ["docs/**", "**.md"])

    def test_a_documentation_change_is_documentation_only(self):
        commit(self.clone, {"docs/data.txt": "d\n", "tests/README.md": "t\n"})
        self.assertTrue(self.docs_only())

    def test_a_source_change_is_not(self):
        commit(self.clone, {"src/b.c": "int b;\n"})
        self.assertFalse(self.docs_only())

    def test_a_mixed_change_is_not(self):
        commit(self.clone, {"README.md": "b\n", "scripts/check.sh": "true\n"})
        self.assertFalse(self.docs_only())

    def test_a_source_file_moved_into_the_documentation_is_not(self):
        (self.clone / "docs").mkdir()
        git(self.clone, "mv", "src/a.c", "docs/a.md")
        commit(self.clone, {})
        self.assertEqual(["docs/a.md", "src/a.c"], self.changed().files)
        self.assertFalse(self.docs_only())

    def test_a_source_change_among_many_documents_is_not(self):
        files = {f"docs/{'n' * 80}-{number}.md": "d\n" for number in range(1500)}
        commit(self.clone, {"a.c": "int a;\n", **files})
        self.assertFalse(self.docs_only())

    def test_an_empty_change_is_not(self):
        commit(self.clone, {})
        self.assertEqual([], self.changed().files)
        self.assertFalse(self.docs_only())

    def test_changes_made_only_on_the_target_branch_are_not_counted(self):
        commit(self.origin, {"src/main-only.c": "int m;\n"})
        git(self.clone, "fetch", "-q", "origin")
        mine = commit(self.clone, {"docs/mine.md": "m\n"})
        change = self.changed()
        self.assertEqual(["docs/mine.md"], change.files)
        self.assertEqual(git(self.clone, "rev-parse", f"{mine}^"), change.diff_base)

    def test_a_previous_commit_that_a_shallow_clone_lacks_is_fetched(self):
        # The post-merge comparison base is the commit before the push; a clone without it fetches it.
        before = commit(self.origin, {"src/b.c": "int BAD;\n"})
        commit(self.origin, {"src/c.c": "int c;\n"})
        commit(self.origin, {"src/d.c": "int d;\n"})
        shallow = self.root / "shallow"
        git(self.root, "clone", "-q", "--depth", "1", f"file://{self.origin}", str(shallow))
        lacks = subprocess.run(["git", "-C", str(shallow), "cat-file", "-e", before + "^{commit}"],
                               capture_output=True)
        self.assertNotEqual(0, lacks.returncode, "the clone must lack the previous commit")
        self.assertEqual(["src/c.c", "src/d.c"], self.changed(before, shallow).files)

    def test_an_unknown_base_gives_no_change(self):
        self.assertIsNone(self.changed(base="origin/no-such-branch").files)
        self.assertIsNone(self.changed(base="0" * 40).files)
        self.assertIsNone(self.changed(base=None).files)


class ContextTest(unittest.TestCase):
    """The tier and base of `auto` come from either CI system's environment."""

    def context(self, env, event=None):
        with tempfile.TemporaryDirectory() as directory:
            if event is not None:
                path = Path(directory) / "event.json"
                path.write_text(json.dumps(event))
                env = {**env, "GITHUB_EVENT_PATH": str(path)}
            return tiers.ci_context(env)

    def github(self, name, event, **extra):
        return self.context({"GITHUB_ACTIONS": "true", "GITHUB_EVENT_NAME": name, **extra}, event)

    def test_github_events(self):
        draft = self.github("pull_request", {"pull_request": {"draft": True}}, GITHUB_BASE_REF="main")
        ready = self.github("pull_request", {"pull_request": {"draft": False}}, GITHUB_BASE_REF="main")
        self.assertEqual(("fast", "origin/main", "change-request"), draft)
        self.assertEqual(("full", "origin/main", "change-request"), ready)
        repository = {"default_branch": "main"}
        merged = self.github("push", {"before": "a" * 40, "repository": repository}, GITHUB_REF="refs/heads/main")
        self.assertEqual(("full", "a" * 40, "post-merge"), merged)
        created = self.github("push", {"before": "0" * 40, "repository": repository}, GITHUB_REF="refs/heads/main")
        self.assertEqual(("full", None, "post-merge"), created)
        branch = self.github("push", {"before": "a" * 40, "repository": repository}, GITHUB_REF="refs/heads/topic")
        self.assertEqual(("fast", "origin/main", "branch"), branch)
        self.assertEqual(("nightly", None, "scheduled"), self.github("schedule", {}))
        self.assertEqual(("full", None, "manual"), self.github("workflow_dispatch", {}))
        queue = self.github("merge_group", {"merge_group": {"base_sha": "b" * 40}})
        self.assertEqual(("full", "b" * 40, "merge-queue"), queue)

    def test_jenkins_builds(self):
        jenkins = {"JENKINS_URL": "https://ci.example.invalid/"}
        change = self.context({**jenkins, "CHANGE_ID": "12", "CHANGE_TARGET": "main", "BRANCH_NAME": "PR-12"})
        self.assertEqual(("full", "origin/main", "change-request"), change)
        merged = self.context({**jenkins, "BRANCH_NAME": "main", "GIT_PREVIOUS_SUCCESSFUL_COMMIT": "c" * 40})
        self.assertEqual(("full", "c" * 40, "post-merge"), merged)
        first = self.context({**jenkins, "BRANCH_NAME": "main"})
        self.assertEqual(("full", None, "first-build"), first)
        branch = self.context({**jenkins, "BRANCH_NAME": "feature/x"})
        self.assertEqual(("fast", "origin/main", "branch"), branch)
        timer = self.context({**jenkins, "BRANCH_NAME": "main", "CRUX_CI_TRIGGER": "timer"})
        self.assertEqual(("nightly", None, "scheduled"), timer)
        other_default = self.context({**jenkins, "BRANCH_NAME": "develop", "CRUX_CI_DEFAULT_BRANCH": "develop"})
        self.assertEqual("full", other_default[0])

    def test_a_local_run_is_fast_against_main(self):
        self.assertEqual(("fast", "origin/main", "local"), self.context({}))


class RunnerTest(unittest.TestCase):
    """Run a small manifest end to end through scripts/ci/run-tier.sh."""

    MANIFEST = textwrap.dedent("""\
        version = 1
        [selection]
        docs = ["docs/**"]
        escalate = []
        max_components = 3
        [components]
        a = ["a/**"]
        [jobs.one]
        description = "one"
        env = { CRUX_TEST_JOB_VALUE = "job" }
        [jobs.two]
        description = "two"
        [[check]]
        id = "first"
        job = "one"
        run = "echo first-ran $CRUX_TEST_JOB_VALUE $CRUX_CI_TIER"
        [[check]]
        id = "fails"
        job = "one"
        run = "echo about-to-fail; exit 3"
        [[check]]
        id = "after"
        job = "one"
        run = "echo after-ran"
        [[check]]
        id = "report"
        job = "one"
        run = "echo report-ran; exit 4"
        tiers = ["nightly"]
        advisory = true
        [[check]]
        id = "other"
        job = "two"
        run = "echo other-ran"
        """)

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-runner-test-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        git(self.root, "init", "-q")
        (self.root / "checks.toml").write_text(self.MANIFEST)
        commit(self.root, {"a/x.c": "x\n"})

    def run_tier(self, *arguments):
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(("GITHUB_", "CHANGE_", "JENKINS_", "CRUX_CI_"))}
        env["CRUX_CI_PYTHON"] = sys.executable
        command = [str(REPO / "scripts/ci/run-tier.sh"), *arguments, "--manifest", str(self.root / "checks.toml"),
                   "--root", str(self.root)]
        return subprocess.run(command, cwd=self.root, env=env, capture_output=True, text=True, check=False)

    def test_the_first_failure_stops_the_job_and_names_the_rerun(self):
        result = self.run_tier("full", "--job", "one")
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn("first-ran job full", result.stdout)
        self.assertIn("about-to-fail", result.stdout)
        self.assertNotIn("after-ran", result.stdout)
        self.assertNotIn("other-ran", result.stdout)
        self.assertIn("fails failed (exit 3)", result.stderr)
        self.assertIn("scripts/ci/run-tier.sh full --job one --check fails", result.stderr)
        self.assertIn("docs/ci.md", result.stderr)

    def test_junit_and_logs_are_written(self):
        self.run_tier("full", "--job", "one")
        suite = ET.parse(self.root / "build/ci/one.junit.xml").getroot().find("testsuite")
        cases = {case.get("name"): case for case in suite.iter("testcase")}
        self.assertEqual({"first", "fails", "after"}, set(cases))
        self.assertIsNone(cases["first"].find("failure"))
        self.assertIsNotNone(cases["fails"].find("failure"))
        self.assertIsNotNone(cases["after"].find("skipped"))
        self.assertEqual("1", suite.get("failures"))
        self.assertIn("about-to-fail", (self.root / "build/ci/logs/one/fails.log").read_text())

    def test_an_advisory_check_runs_after_a_failure_and_never_fails_the_job(self):
        result = self.run_tier("nightly", "--job", "one")
        self.assertEqual(1, result.returncode)
        self.assertIn("report-ran", result.stdout)
        self.assertIn("advisory", result.stderr)

    def test_an_advisory_failure_alone_passes(self):
        result = self.run_tier("nightly", "--job", "one", "--check", "report")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("warning", result.stderr)

    def test_a_named_check_runs_alone(self):
        result = self.run_tier("full", "--job", "one", "--check", "first")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertNotIn("about-to-fail", result.stdout)

    def test_plan_and_count_run_nothing(self):
        plan = self.run_tier("full", "--job", "two", "--plan")
        self.assertEqual(0, plan.returncode, plan.stderr)
        self.assertIn("other", plan.stdout)
        self.assertNotIn("other-ran", plan.stdout)
        count = self.run_tier("full", "--job", "one", "--count")
        self.assertEqual("3", count.stdout.strip())

    def test_a_job_with_nothing_selected_passes(self):
        commit(self.root, {"docs/x.md": "x\n"})
        result = self.run_tier("full", "--job", "two", "--base", "HEAD^")
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("No checks selected", result.stdout)

    def test_usage_errors_exit_2(self):
        self.assertEqual(2, self.run_tier("sometimes").returncode)
        self.assertEqual(2, self.run_tier("full", "--job", "three").returncode)
        self.assertEqual(2, self.run_tier("full", "--check", "missing").returncode)


class UnittestPartitionTest(unittest.TestCase):
    """The large tests/build cases and the rest together are every case, each once."""

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="crux-partition-test-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        (self.root / "test_one.py").write_text(textwrap.dedent("""\
            import unittest
            class A(unittest.TestCase):
                def test_quick(self):
                    print("ran-quick")
                def test_slow(self):
                    print("ran-slow")
            class B(unittest.TestCase):
                def test_other(self):
                    print("ran-other")
            """))
        (self.root / "large.txt").write_text("# comment\ntest_one.A.test_slow\n")

    def run_partition(self, *arguments):
        command = [sys.executable, str(REPO / "scripts/ci/run_unittests.py"), "-s", str(self.root), *arguments]
        return subprocess.run(command, capture_output=True, text=True, check=False)

    def test_exclude_and_only_partition_the_cases(self):
        rest = self.run_partition("--exclude-from", str(self.root / "large.txt"))
        large = self.run_partition("--only-from", str(self.root / "large.txt"))
        self.assertEqual(0, rest.returncode, rest.stderr)
        self.assertEqual(0, large.returncode, large.stderr)
        self.assertIn("ran-quick", rest.stdout)
        self.assertIn("ran-other", rest.stdout)
        self.assertNotIn("ran-slow", rest.stdout)
        self.assertIn("ran-slow", large.stdout)
        self.assertNotIn("ran-quick", large.stdout)

    def test_a_listed_case_that_does_not_exist_is_an_error(self):
        (self.root / "large.txt").write_text("test_one.A.test_renamed\n")
        for option in ("--exclude-from", "--only-from"):
            with self.subTest(option=option):
                result = self.run_partition(option, str(self.root / "large.txt"))
                self.assertEqual(2, result.returncode)
                self.assertIn("test_one.A.test_renamed", result.stderr)

    def test_a_failing_case_fails_the_run(self):
        (self.root / "test_two.py").write_text(
            "import unittest\nclass C(unittest.TestCase):\n    def test_bad(self):\n        self.fail('x')\n")
        self.assertEqual(1, self.run_partition("--exclude-from", str(self.root / "large.txt")).returncode)

    def test_the_large_list_names_existing_cases(self):
        large = REPO / "scripts/ci/large-tests.txt"
        ids = [line.strip() for line in large.read_text().splitlines() if line.strip() and not line.startswith("#")]
        self.assertTrue(ids)
        for test_id in ids:
            module, class_name, method = test_id.split(".")
            with self.subTest(test=test_id):
                sources = list(REPO.glob(f"tests/**/{module}.py"))
                self.assertTrue(sources, f"{module}.py not found")
                self.assertTrue(any(f"class {class_name}(" in s.read_text() and f"def {method}(" in s.read_text()
                                    for s in sources))


def workflow_job(path, job):
    """Return the text of one job of a workflow, up to the next job."""
    lines = path.read_text().splitlines()
    start = lines.index(f"  {job}:")
    end = next((i for i in range(start + 1, len(lines)) if re.match(r"  \S", lines[i])), len(lines))
    return "\n".join(lines[start:end])


PINS = r"\b([A-Za-z][\w-]*==[\d.]+)"


class JenkinsTest(unittest.TestCase):
    """The Jenkins wrapper runs the same jobs with the same tools as the GitHub workflows."""

    @classmethod
    def setUpClass(cls):
        cls.jenkinsfile = (REPO / "Jenkinsfile").read_text()
        cls.run_job = (REPO / "scripts/ci/jenkins/run-job.sh").read_text()
        cls.manifest = tiers.load_manifest(MANIFEST)

    def jenkins_pins(self, job):
        for line in self.run_job.splitlines():
            match = re.match(r"\s+([\w*| -]+)\) tools=\"(.*)\" ;;$", line)
            if not match:
                continue
            labels = [label.strip() for label in match.group(1).split("|")]
            if job in labels or any(label.endswith("*") and job.startswith(label[:-1]) for label in labels):
                return set(re.findall(PINS, match.group(2)))
        self.fail(f"run-job.sh has no tools line for {job}")

    def test_every_job_has_a_stage_that_runs_it(self):
        stages = re.findall(r"stage\('([\w-]+)'\) \{\n\s+agent .*\n\s+steps \{ script \{ run(?:Web|Agent)?Job\('([\w-]+)'\) \} \}",
                            self.jenkinsfile)
        # The sonar stage of Code Analysis also runs coverage-host, through scripts/ci/jenkins/sonar.sh,
        # for the SonarCloud report.
        self.assertIn("stage('sonar') {", self.jenkinsfile)
        self.assertIn("run-job.sh coverage-host", (REPO / "scripts/ci/jenkins/sonar.sh").read_text())
        self.assertEqual(sorted((job, job) for job in self.manifest.jobs), sorted(stages))

    def test_the_coverage_gate_runs_in_a_blocking_stage(self):
        # The one coverage gate (ADR-0009 T12) is coverage-host-gate. The framework gate that it
        # replaced ran in the blocking Build and Test stage, so coverage-host runs there too. The
        # sonar stage of Code Analysis, in warning mode, runs the job again for its report.
        build = self.jenkinsfile[self.jenkinsfile.index("        stage('Build and Test') {"):
                                 self.jenkinsfile.index("        stage('Code Analysis') {")]
        self.assertRegex(build, r"stage\('coverage-host'\) \{\n\s+agent .*\n\s+steps \{ script \{ runJob\('coverage-host'\) \} \}")
        self.assertRegex(self.jenkinsfile, r"'Build and Test'\s*: 'blocking'")
        gate = next(c for c in self.manifest.checks if c.id == "coverage-host-gate")
        self.assertEqual("coverage-host", gate.job)
        self.assertFalse(gate.advisory)

    def test_every_job_has_tools_in_the_jenkins_set_up(self):
        for job in self.manifest.jobs:
            with self.subTest(job=job):
                self.jenkins_pins(job)

    def test_the_secret_scan_stage_installs_no_tool_and_runs_in_the_ci_image(self):
        # scripts/ci/secret-scan.sh downloads its own pinned Gitleaks; the stage needs only the image.
        self.assertEqual(set(), self.jenkins_pins("secret-scan"))
        self.assertRegex(self.jenkinsfile, r"stage\('secret-scan'\) \{\n\s+agent .*\n\s+steps \{ script \{ runJob\('secret-scan'\) \} \}")

    def test_every_container_stage_uses_the_image_without_j_link(self):
        # Only the web stages run on their agent; every other job runs in the CI image, which
        # scripts/ci/jenkins/ci-image.sh builds from the ci stage without J-Link.
        web = re.findall(r"runWebJob\('([\w-]+)'\)", self.jenkinsfile)
        self.assertEqual(sorted(job for job in self.manifest.jobs if job.startswith("web-")), sorted(web))
        self.assertEqual(len(web), self.jenkinsfile.count("label 'crux-web'"))
        image = (REPO / "scripts/ci/jenkins/ci-image.sh").read_text()
        self.assertIn("build_args=(--build-arg CRUX_JLINK=0 --target ci -f .devcontainer/Dockerfile)", image)

    def test_the_stages_call_only_the_repository_scripts(self):
        commands = re.findall(r"\bsh \"([^\"]+)\"", self.jenkinsfile)
        self.assertEqual(["scripts/ci/jenkins/run-job.sh ${job}", "scripts/ci/${suites}.sh"], commands)
        self.assertEqual(["wolf-suites"], re.findall(r"runOptionalSuites\('([^']+)'\)", self.jenkinsfile))
        self.assertEqual({"scripts/ci/jenkins/sonar.sh", "scripts/ci/jenkins/build-dev-image.sh build/publish/images",
                          "scripts/ci/jenkins/publish-azure-artifacts.sh build/publish/archive build/publish/images"},
                         set(re.findall(r"\bsh '([^']+)'", self.jenkinsfile)))
        # The Checkout stage passes its script to runScript, which runs `sh script`; imageScript
        # passes the ci-image.sh calls to sh with returnStdout.
        self.assertEqual(["sh script"], re.findall(r"^\s+(sh (?![\"'])\S+)", self.jenkinsfile, re.MULTILINE))
        scripts = re.findall(r"runScript\('[^']+', '([^']+)'\)", self.jenkinsfile)
        self.assertEqual(["scripts/ci/jenkins/pre-check.sh"], scripts)
        self.assertEqual({"scripts/ci/jenkins/ci-image.sh prepare", "scripts/ci/jenkins/ci-image.sh ensure"},
                         set(re.findall(r"imageScript\('([^']+)'\)", self.jenkinsfile)))
        self.assertIn('exec scripts/ci/run-tier.sh "$tier" --job "$job"', self.run_job)

    @unittest.skipUnless(WORKFLOWS.is_dir(), NO_GITHUB)
    def test_the_tools_match_the_github_workflows(self):
        workflows = REPO / ".github/workflows"
        cases = {
            "host": workflow_job(workflows / "host.yml", "host"),
            "coverage-host": workflow_job(workflows / "coverage.yml", "host"),
            "coverage-native-sim": workflow_job(workflows / "coverage.yml", "native-sim"),
        }
        # The matrix jobs: one workflow job runs each of these map file jobs.
        matrices = {"host-": ("host.yml", "host-other"), "zephyr-": ("zephyr.yml", "shard"),
                    "psa-": ("psa-crypto.yml", "psa-crypto")}
        for job in self.manifest.jobs:
            for prefix, (workflow, key) in matrices.items():
                if job.startswith(prefix):
                    cases[job] = workflow_job(workflows / workflow, key)
        for job, text in cases.items():
            with self.subTest(job=job):
                self.assertEqual(set(re.findall(PINS, text)), self.jenkins_pins(job))

    @unittest.skipUnless(WORKFLOWS.is_dir(), NO_GITHUB)
    def test_the_coverage_workflow_runs_the_coverage_checks(self):
        # coverage.yml calls the coverage scripts directly (ADR-0009, acceptance criterion 5).
        coverage = (REPO / ".github/workflows/coverage.yml").read_text()
        checks = [c for c in self.manifest.checks if c.job in COVERAGE_JOBS]
        self.assertEqual(5, len(checks))
        for check in checks:
            with self.subTest(check=check.id):
                self.assertIn(check.run, coverage)
        for job in COVERAGE_JOBS:
            with self.subTest(plan=job):
                self.assertIn(f'scripts/ci/run-tier.sh "$TIER" --job {job} --count', coverage)

    @unittest.skipUnless(WORKFLOWS.is_dir(), NO_GITHUB)
    def test_no_github_workflow_runs_the_jenkins_files(self):
        for workflow in (REPO / ".github/workflows").glob("*.yml"):
            with self.subTest(workflow=workflow.name):
                self.assertNotIn("Jenkinsfile", workflow.read_text())
                self.assertNotIn("scripts/ci/jenkins", workflow.read_text())


if __name__ == "__main__":
    unittest.main()
