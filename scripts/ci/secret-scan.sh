#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Scan the tracked files of the checkout for secrets, and fail on a finding.
#
#   scripts/ci/secret-scan.sh
#
# The secret scan of specification criterion 41 (requirement Q1), on every change: Gitleaks, at a
# pinned release whose archive is checked against its SHA-256, scans with its default rules (private
# keys, API tokens, passwords in known formats) and prints each finding with the secret redacted. A
# finding fails the check. There is no .gitleaks.toml, so no rule is turned off; .gitleaksignore at
# the repository root lists the fingerprints of reviewed false positives, and
# tests/framework/tooling/test_secret_scan.py keeps that list fixed. Run from the repository root.
# Nothing is uploaded. Label: a secret scan is documented but optional (GitHub documentation, secret
# scanning; specification section 6.4, Q1). The tool, Gitleaks, is documented but optional (Gitleaks
# README, read: its dir command and its setup options; no standard names it), as the specification
# leaves it open (section 6.3).
#
# Two scans, each from inside its folder so that a fingerprint is path:rule:line with the path
# relative to the repository root, the same in both:
# 1. A copy of the framework's tracked files (scripts/framework/framework_trees.py), as the
#    framework's own repository was scanned before it became part of Crux (ADR-0032).
# 2. An export of every tracked file of the index (git checkout-index, whose manual gives this
#    "export an entire tree" use; sparse-checkout entries included), so Crux's own files are
#    scanned too, and untracked build output and .git are not.
# Then the tests of this script run on the downloaded binary: a fake token, planted in a temporary
# repository, must fail the scan in a framework path and in a Crux path.
#
# CRUX_GITLEAKS names a local Gitleaks binary for the tests and for a run outside Linux; it must
# report the pinned version. CI does not set it, so CI always uses the checked archive.
set -euo pipefail

GITLEAKS_VERSION=8.30.1
GITLEAKS_SHA256=551f6fc83ea457d62a0d98237cbad105af8d557003051f41f3e7ca7b3f2470eb

repo="$PWD"
tool="$(mktemp -d)"
trap 'rm -rf "$tool"' EXIT
if [[ -n "${CRUX_GITLEAKS:-}" ]]; then
  if [[ "$("$CRUX_GITLEAKS" version)" != "$GITLEAKS_VERSION" ]]; then
    echo "CRUX_GITLEAKS is not Gitleaks ${GITLEAKS_VERSION}. Unset it, or name a binary of that release." >&2
    exit 2
  fi
  echo "Using the local Gitleaks binary of CRUX_GITLEAKS: no SHA-256 check and no self-test." >&2
  cp "$CRUX_GITLEAKS" "$tool/gitleaks"
  downloaded=0
else
  archive="$tool/gitleaks.tar.gz"
  curl --fail --silent --show-error --location --retry 3 --output "$archive" \
    "https://github.com/gitleaks/gitleaks/releases/download/v${GITLEAKS_VERSION}/gitleaks_${GITLEAKS_VERSION}_linux_x64.tar.gz"
  echo "${GITLEAKS_SHA256}  ${archive}" | sha256sum --check --strict -
  tar -xzf "$archive" -C "$tool" gitleaks
  downloaded=1
fi
mkdir "$tool/tree"
root="$(python3 scripts/framework/framework_trees.py --copy "$tool/tree")"
cd "$root"
"$tool/gitleaks" dir . --redact --no-banner --verbose --exit-code 1
cd "$repo"
git checkout-index --all --ignore-skip-worktree-bits --prefix="$tool/all/"
cd "$tool/all"
"$tool/gitleaks" dir . --redact --no-banner --verbose --exit-code 1
cd "$repo"
if [[ "$downloaded" == 1 ]]; then
  CRUX_GITLEAKS="$tool/gitleaks" python3 -m unittest discover -s tests/framework/tooling -p test_secret_scan.py -v
fi
