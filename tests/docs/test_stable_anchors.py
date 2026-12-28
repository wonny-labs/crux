# SPDX-License-Identifier: Apache-2.0
"""Keep the documentation targets that code, tests, headers and templates cite.

Scripts, tests, public headers, templates and workflows name documentation pages, anchors,
headings, numbered sections and steps in their messages and comments. A reader who follows one
must land on the text it names. Each entry below is one such target and the files that cite it.
The test checks only these registered targets, not every reference: it does not search for citations.

To change a target, either leave a heading at the old place with one sentence and a link, or change
the target together with every file that cites it, in one approved change, and update this list.
Documentation guidelines section 3 states the rule.
"""

import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]

# (page, kind, value, cited by). Kinds:
#   path     the page exists
#   anchor   a heading on the page has this GitHub anchor
#   heading  a heading on the page has this text
#   prefix   a heading on the page starts with this text, such as "6.", "Part 1" or "Boundary checks"
#   step     a numbered list item or a table row on the page starts with this step number
TARGETS = (
    ("docs/decisions/0032-one-repository-for-crux-and-its-framework.md", "prefix", "Boundary checks",
     "scripts/check-core-framework-boundary.py:14"),
    ("docs/framework/adding-a-capability.md", "anchor", "files-that-need-a-reviewed-change",
     "tests/framework/tooling/test_docs_navigation.py, docs/glossary.md"),
    ("docs/framework/architecture.md", "anchor", "how-crux-is-consumed",
     "tests/framework/tooling/test_docs_navigation.py"),
    ("docs/framework/architecture.md", "anchor", "ci-as-the-reference",
     "tests/framework/tooling/test_docs_quickstart.py"),
    ("docs/framework/board-bring-up.md", "anchor", "2-connect-the-probe",
     "tests/framework/tooling/test_tutorial_and_board.py"),
    ("docs/framework/board-bring-up.md", "anchor", "3-open-the-dev-container-with-the-probe",
     "tests/framework/tooling/test_tutorial_and_board.py"),
    ("docs/framework/board-bring-up.md", "anchor", "other-boards", "tests/framework/tooling/test_board_support.py"),
    ("docs/framework/board-bring-up.md", "anchor", "vs-code-tasks-and-debug-profiles",
     "tests/framework/tooling/test_tutorial_and_board.py"),
    ("docs/board-jlink-usbipd.md", "step", "1", "scripts/bootstrap.sh, tests/build/test_bootstrap_board_host.py"),
    ("docs/board-jlink-usbipd.md", "step", "3",
     "scripts/bootstrap.sh, tests/build/test_jlink_board_container.py, tests/build/test_bootstrap.py"),
    ("docs/board-jlink-usbipd.md", "anchor", "if-a-step-fails",
     "scripts/bootstrap.sh, tests/build/test_bootstrap_board_host.py, tests/build/test_vscode_workspace.py"),
    ("docs/board-jlink-usbipd.md", "anchor", "steps", "tests/framework/tooling/test_tutorial_and_board.py"),
    ("docs/board-jlink-usbipd.md", "anchor", "the-dev-container-and-the-board",
     "tests/framework/tooling/test_tutorial_and_board.py"),
    ("docs/build.md", "anchor", "hardware-integration-tests", "tests/build/test_product_style.py"),
    ("docs/build.md", "anchor", "linux-host-in-vs-code", "tests/build/test_vscode_workspace.py"),
    ("docs/build.md", "anchor", "vs-code", "tests/build/test_host_run_targets.py"),
    ("docs/ci.md", "anchor", "azure-artifacts",
     "Jenkinsfile, scripts/ci/jenkins/build-dev-image.sh, scripts/ci/jenkins/publish-azure-artifacts.sh, "
     "tests/build/test_build_dev_image.py, tests/build/test_publish_azure_artifacts.py"),
    ("docs/ci.md", "anchor", "boundary-checks", "scripts/check-core-framework-boundary.py"),
    ("docs/ci.md", "anchor", "ci-image", "scripts/ci/jenkins/ci-image.sh, tests/build/test_ci_image.py"),
    ("docs/ci.md", "anchor", "common-errors", "scripts/ci/jenkins/ci-image.sh, tests/build/test_ci_image.py"),
    ("docs/ci.md", "anchor", "comparison-base", "scripts/ci/check-patch-range.sh"),
    ("docs/ci.md", "anchor", "copies-without-github", "tests/framework/tooling/ci_map.py, tests/build/test_ci_*.py"),
    ("docs/ci.md", "anchor", "framework-jobs",
     "scripts/framework/framework_trees.py, scripts/ci/prepare-job.sh, .github/workflows/ci.yml, framework.yml"),
    ("docs/ci.md", "anchor", "jenkins", "scripts/ci/jenkins/run-job.sh, scripts/ci/jenkins/ci-image.sh"),
    ("docs/ci.md", "anchor", "merge-gate", "scripts/ci/ci_gate.py, tests/build/test_ci_gate.py, .github/workflows/*.yml"),
    ("docs/ci.md", "anchor", "pre-check", "scripts/ci/jenkins/pre-check.sh, tests/build/test_jenkins_pre_check.py"),
    ("docs/ci.md", "anchor", "sonarcloud", "scripts/ci/jenkins/sonar.sh, tests/build/test_sonar.py"),
    ("docs/ci.md", "anchor", "stage-switches", "tests/build/test_jenkins_pipeline.py"),
    ("docs/framework/contributing.md", "anchor", "build-and-test",
     "tests/framework/tooling/test_docs_quickstart.py, tests/framework/tooling/test_docs_navigation.py"),
    ("docs/framework/design/framework-spec.md", "prefix", "6.2", "scripts/framework/check_tls_policy.py"),
    ("docs/framework/design/framework-spec.md", "prefix", "7.2", "scripts/framework/check_board_names.py"),
    ("docs/credential-store.md", "anchor", "limits", "components/credential/ports/psa/credential_psa.h"),
    ("docs/file-contract.md", "anchor", "root-byte-limits",
     "components/file/ports/linux/file_linux.h, components/file/src/file_port.h, tests/native/credential_littlefs/main.c"),
    ("docs/framework/tutorial.md", "prefix", "3.", "scripts/ci/devcontainer-exec.sh"),
    ("docs/getting-started.md", "prefix", "6.",
     "scripts/bootstrap.sh, tests/build/test_bootstrap.py, tests/framework/tooling/test_docs_quickstart.py"),
    ("docs/getting-started.md", "anchor", "2-folder-layout",
     "scripts/bootstrap-zephyr.sh, README.md, tests/framework/tooling/test_docs_quickstart.py"),
    ("docs/getting-started.md", "anchor", "4-network-and-proxy-prerequisites", "scripts/devcontainer-image.sh"),
    ("docs/getting-started.md", "anchor", "prebuilt-dev-container-image",
     "scripts/devcontainer-image.sh, tests/build/test_devcontainer_image.py"),
    ("docs/getting-started.md", "anchor", "seed-a-new-workspace", "tests/build/test_bootstrap_zephyr_update.py"),
    ("docs/framework/getting-started.md", "anchor", "prerequisites",
     "tests/framework/tooling/test_tutorial_and_board.py"),
    ("docs/framework/getting-started.md", "anchor", "set-up-the-dev-container",
     "tests/framework/tooling/test_docs_quickstart.py"),
    ("docs/management-in-a-product.md", "anchor", "factory-reset",
     "components/credential/ports/zephyr/include/crux/credential_store_zephyr.h, tests/native/file_littlefs_blk/main.c"),
    ("docs/boards/mimxrt1060_evkb.md", "anchor", "flash-and-debug", "tests/build/test_docs_onboarding.py"),
    ("docs/naming-registry.md", "anchor", "rules-for-crux-names", "tests/build/test_naming_registry.py"),
    ("docs/native-management-composition.md", "anchor", "what-each-port-maps", "tests/access/clock_fault.c"),
    ("docs/porting-to-a-new-board.md", "anchor", "board-neutral-conventions", "tests/build/test_board_neutral_zephyr.py"),
    ("docs/product-composition.md", "heading", "Identity",
     "scripts/firmware_identity.py, scripts/record-build-provenance.py, scripts/framework/release/assemble_bundle.py, "
     "scripts/framework/release/rebuild_compare.py, scripts/framework/budgets/collect.py, scripts/ci/checks.toml, "
     "tests/build/test_firmware_identity.py"),
    ("docs/product-composition.md", "heading", "Keeping the token from the build", "scripts/crux-pin-bot.py"),
    ("docs/product-composition.md", "anchor", "old-name-crux-pilot", "scripts/update-crux-pin.py"),
    ("docs/product-composition.md", "anchor", "sbom", "scripts/check-spdx-output.py"),
    ("docs/product-composition.md", "anchor", "release", "tests/build/test_product_template.py, templates/product"),
    ("docs/product-composition.md", "anchor", "keeping-the-crux-pin-current", "templates/product, products copied from it"),
    ("docs/product-composition.md", "anchor", "structure", "templates/product, templates/organisation-manifest"),
    ("docs/product-composition.md", "anchor", "soft-forks", "templates/product, templates/organisation-manifest"),
    ("docs/product-composition.md", "anchor", "commercial-editions", "templates/product, templates/organisation-manifest"),
    ("docs/product-release.md", "anchor", "clean-tree-check", "scripts/check-release-clean-tree.py"),
    ("docs/psa-crypto-qualification.md", "anchor", "decisions", "cmake/CruxPsaCrypto.cmake"),
    ("tests/README.md", "anchor", "board-input", "scripts/ci/checks.toml, scripts/lib/board.sh, .github/workflows/zephyr.yml"),
    ("patches/zephyr/README.md", "anchor", "tcp-initial-sequence-number-that-fails-closed", "scripts/prepare-tcp-isn.py"),
    ("patches/zephyr/README.md", "anchor", "imx-rt-trng-driver-lock", "zephyr/prepare_entropy_mcux_trng.py"),
    ("docs/framework/repository-readme.md", "anchor", "supported-boards",
     "tests/framework/tooling/test_tutorial_and_board.py, tests/framework/tooling/test_board_support.py"),
    ("docs/rt1060-bench-freeze-and-capture-design.md", "prefix", "Part 1",
     "scripts/freeze-patched-zephyr.sh, tests/target/patched_zephyr.py, tests/target/zephyr_tree.py"),
    ("docs/rt1060-bench-freeze-and-capture-design.md", "prefix", "Part 2",
     "tests/build/test_m5_watch_mode.py, tests/target/bench_image.py, tests/target/zephyr_tree.py"),
    # "parts 3 and 2" in the citing file: the page has no Part 3; section 3 of Part 1 holds the tree digest it uses.
    ("docs/rt1060-bench-freeze-and-capture-design.md", "prefix", "3.", "tests/target/zephyr_tree.py"),
    ("docs/plans/samples-layout-proposal.md", "prefix", "5.", "tests/board_images/sd_card_*/testcase.yaml"),
    ("docs/secure-boot-board-test-procedure.md", "prefix", "4.",
     "scripts/test-boot-composition.sh, tests/build/test_boot_composition.py"),
    ("docs/secure-boot-board-test-procedure.md", "prefix", "5.", "tests/target/boot-bench/_jlink-common.sh"),
    ("docs/plans/secure-management-design.md", "anchor", "provider-profiles",
     "components/ssh/ports/zephyr/provider_sources.cmake, tests/native/management_composition/composition/ssh.cmake"),
    ("docs/ssh-wolf-provider.md", "anchor", "resource-use",
     "tests/native/management_composition/composition/crux_native_management_ssh.h"),
    ("docs/ssh-wolf-provider.md", "anchor", "room-for-a-new-client", "components/ssh/src/crux_ssh_admission.h"),
    ("docs/ssh-wolf-provider.md", "anchor", "waiting-for-a-client", "components/ssh/src/crux_ssh_wait.h"),
    ("docs/ssh-wolf-provider.md", "anchor", "wire-checks", "components/ssh/src/crux_ssh_wire.h"),
    ("tests/suites.md", "anchor", "test-coverage",
     "scripts/coverage-host.sh, scripts/coverage-summary.py, tests/framework/host/CMakeLists.txt, "
     ".github/workflows/coverage.yml"),
    ("tests/suites.md", "anchor", "test-only-scenarios-and-board-test-images", "tests/build/test_samples_readme.py"),
    ("docs/test-foundation-proposal.md", "anchor", "device-control-contract", "tools/device_control/README.md"),
    ("docs/thread-sync.md", "anchor", "priority-map-of-crux-threads", "components/service_priority/src/service_priority.h"),
    ("docs/tls-certificate.md", "step", "6",
     "tests/build/test_management_target_lists.py, tests/zephyr/management_rt1060_compile/src/mgmt_start.c"),
    ("docs/choosing-an-api.md", "prefix", "Frozen for new product code",
     "tests/build/test_frozen_header_guard.py, six public headers (path)"),
    ("docs/choosing-an-api.md", "heading", "Coexistence in one image", "tests/build/test_frozen_header_guard.py"),
    ("docs/component-readiness.md", "path", "", "products and their analyses"),
    ("docs/configuration-contract.md", "path", "", "products and their analyses"),
    ("docs/cli-contract.md", "path", "", "products and their analyses"),
    ("docs/architecture.md", "path", "", "products and their analyses"),
    ("docs/boards/README.md", "path", "", "family and product repositories"),
    ("docs/tutorial.md", "path", "", "family and product repositories"),
    ("docs/implementation-status.md", "path", "", "AGENTS.md"),
    ("docs/baseline.md", "path", "", "AGENTS.md"),
)

# Two citations name nothing to resolve in this repository, so they are not listed:
# - "naming-inventory.md section H" in scripts/framework/rename-map.tsv: that page is not in this repository.
# - "README.md#status-and-limits" in tests/build/test_readme_scope.py: the test asserts that the link is absent.

HEADING = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
FENCE = re.compile(r"^\s*(```|~~~)")


def slug(text):
    """The anchor GitHub gives a heading."""
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text).strip().lower().replace("`", "")
    text = re.sub(r"[^\w\- ]", "", text)
    return text.replace(" ", "-")


def headings(text):
    found, in_fence = [], False
    for line in text.splitlines():
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        match = None if in_fence else HEADING.match(line)
        if match:
            found.append(match.group(2))
    return found


def anchors(text):
    found, seen = set(), {}
    for heading in headings(text):
        base = slug(heading)
        count = seen.get(base, 0)
        seen[base] = count + 1
        found.add(base if count == 0 else f"{base}-{count}")
    found.update(re.findall(r"<a\s+(?:id|name)=\"([^\"]+)\"", text))
    return found


def resolves(text, kind, value):
    if kind == "path":
        return True
    if kind == "anchor":
        return value in anchors(text)
    if kind == "heading":
        return value in headings(text)
    if kind == "prefix":
        return any(re.match(rf"{re.escape(value)}(?:[\s.:]|$)", h) for h in headings(text))
    if kind == "step":
        return re.search(rf"(?m)^(?:{re.escape(value)}\. |\| {re.escape(value)} \|)", text) is not None
    raise ValueError(kind)


class StableTargets(unittest.TestCase):
    def test_every_cited_target_resolves(self):
        missing = []
        for page, kind, value, cited_by in TARGETS:
            path = REPO / page
            if not path.is_file():
                missing.append(f"{page}: the page is missing (cited by {cited_by})")
            elif not resolves(path.read_text(encoding="utf-8"), kind, value):
                missing.append(f"{page}: no {kind} '{value}' (cited by {cited_by})")
        self.assertEqual([], missing, "\n" + "\n".join(missing))

    def test_the_kinds_find_what_they_name(self):
        text = "# Part 1: B2\n## 6. Set up\n### Keeping the token\n1. **First**\n| 6 | call |\n```\n## 9. Not a heading\n```\n"
        self.assertTrue(resolves(text, "prefix", "Part 1"))
        self.assertTrue(resolves(text, "prefix", "6."))
        self.assertFalse(resolves(text, "prefix", "9."))
        self.assertTrue(resolves(text, "anchor", "6-set-up"))
        self.assertTrue(resolves(text, "heading", "Keeping the token"))
        self.assertTrue(resolves(text, "step", "1"))
        self.assertTrue(resolves(text, "step", "6"))
        self.assertFalse(resolves(text, "step", "2"))
        self.assertFalse(resolves(text, "anchor", "keeping"))

    def test_each_page_is_listed_by_its_repository_path(self):
        for page, kind, _, _ in TARGETS:
            with self.subTest(page=page):
                self.assertNotIn("..", page)
                self.assertIn(kind, {"path", "anchor", "heading", "prefix", "step"})


if __name__ == "__main__":
    unittest.main()
