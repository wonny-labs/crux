#!/usr/bin/env bash
# Jenkins only, provisional: sends the JUnit reports and SBOMs that one build archived to an Azure
# Artifacts feed as one Universal Package, in the Publish stage of the root Jenkinsfile
# (docs/ci.md#azure-artifacts). Which files go where, and who promotes them, is not decided yet;
# this script is only the mechanism.
#
#   scripts/ci/jenkins/publish-azure-artifacts.sh ARCHIVE
#
# ARCHIVE holds the build's archived files at their archive paths; the Jenkinsfile copies them there.
# Only the allowed files below are copied into a fresh package folder, build/publish/package, and
# published: the check logs, the SonarCloud files and build/ci/ci-image.txt can carry agent paths,
# site URLs and the registry address, so they stay in Jenkins.
# It publishes only from a build of the main branch (BRANCH_NAME main, no CHANGE_ID).
# The package version is <version.h>-ci.<BUILD_NUMBER>.g<first 12 hex digits of GIT_COMMIT>, which
# is lowercase SemVer 2.0 without build metadata, as Universal Packages require; the description
# names the full commit.
#
# Settings (environment variables):
#   CRUX_AZURE_ARTIFACTS_ORGANIZATION  the organisation URL, https://dev.azure.com/<organisation>
#   CRUX_AZURE_ARTIFACTS_PROJECT       the project of a project-scoped feed; empty for a feed of the
#                                      organisation
#   CRUX_AZURE_ARTIFACTS_FEED          the feed name
#   CRUX_AZURE_ARTIFACTS_PACKAGE       the package name
#   AZURE_DEVOPS_EXT_PAT               the token, from the Jenkins secret text credential named by
#                                      CRUX_AZURE_ARTIFACTS_CREDENTIALS; the Azure CLI reads it from
#                                      the environment
#   BRANCH_NAME, CHANGE_ID, BUILD_NUMBER, GIT_COMMIT  set by Jenkins
set -euo pipefail
doc=docs/ci.md#azure-artifacts
if [[ $# -ne 1 ]]; then
    printf 'Usage: %s ARCHIVE (settings come from the environment). See %s.\n' "$0" "$doc" >&2
    exit 2
fi
archive=$1
package=build/publish/package
# The archive paths that the package holds: the JUnit reports and the SBOMs of docs/ci.md#archived-files.
allowed=(build/base/spdx build/zephyr/core-product/spdx build/zephyr/core-product/spdx3 web/crux-web.cdx.json)
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
cd "$repo"

fail() {
    printf 'error: %s See %s.\n' "$1" "$doc" >&2
    exit "${2:-1}"
}

# Trusted builds only: the default branch, never a change request (which includes forks).
if [[ -n "${CHANGE_ID:-}" || "${BRANCH_NAME:-}" != main ]]; then
    fail "this script publishes only from a build of the main branch, and this build is ${CHANGE_ID:+change request }${BRANCH_NAME:-of no branch}. Run it from the Publish stage of a main build." 2
fi

missing=
[[ -n "${CRUX_AZURE_ARTIFACTS_ORGANIZATION:-}" ]] || missing="$missing CRUX_AZURE_ARTIFACTS_ORGANIZATION"
[[ -n "${CRUX_AZURE_ARTIFACTS_FEED:-}" ]] || missing="$missing CRUX_AZURE_ARTIFACTS_FEED"
[[ -n "${CRUX_AZURE_ARTIFACTS_PACKAGE:-}" ]] || missing="$missing CRUX_AZURE_ARTIFACTS_PACKAGE"
[[ -n "${AZURE_DEVOPS_EXT_PAT:-}" ]] || missing="$missing AZURE_DEVOPS_EXT_PAT (CRUX_AZURE_ARTIFACTS_CREDENTIALS)"
if [[ -n "$missing" ]]; then
    fail "Azure Artifacts is not set up, so nothing was published. Set${missing}." 2
fi
organization=$CRUX_AZURE_ARTIFACTS_ORGANIZATION
feed=$CRUX_AZURE_ARTIFACTS_FEED
name=$CRUX_AZURE_ARTIFACTS_PACKAGE
project=${CRUX_AZURE_ARTIFACTS_PROJECT:-}

https='^https://[^[:space:]]+$'
[[ "$organization" =~ $https ]] ||
    fail "CRUX_AZURE_ARTIFACTS_ORGANIZATION is not an https URL; set it to https://dev.azure.com/<organisation>." 2
# Universal Package names: lowercase, start and end with a letter or digit, only letters, digits and
# non-consecutive dashes, underscores or periods.
name_rule='^[a-z0-9]+([-_.][a-z0-9]+)*$'
[[ "$name" =~ $name_rule ]] ||
    fail "CRUX_AZURE_ARTIFACTS_PACKAGE is $name; use lowercase letters and digits, separated by single dashes, underscores or periods." 2
number_rule='^[1-9][0-9]*$'
[[ "${BUILD_NUMBER:-}" =~ $number_rule ]] ||
    fail "BUILD_NUMBER is '${BUILD_NUMBER:-}'; Jenkins sets it to the build number. Run this script from the Publish stage." 2
commit_rule='^[0-9a-f]{40}$'
[[ "${GIT_COMMIT:-}" =~ $commit_rule ]] ||
    fail "GIT_COMMIT is '${GIT_COMMIT:-}'; Jenkins sets it to the full commit of the build. Run this script from the Publish stage." 2

version=
header=components/base/include/crux/version.h
for part in MAJOR MINOR PATCH; do
    number=$(sed -n "s/^#define CRUX_VERSION_$part \([0-9][0-9]*\)$/\1/p" "$header")
    [[ -n "$number" ]] || fail "$header defines no CRUX_VERSION_$part. Restore it." 2
    version="${version:+$version.}$number"
done
# The g keeps the commit part alphanumeric: a SemVer numeric identifier must not start with 0.
version="$version-ci.$BUILD_NUMBER.g${GIT_COMMIT:0:12}"

case "$archive" in "$package" | "$package"/*) fail "ARCHIVE is inside $package, which this script replaces. Pass the folder of the build's archive." 2 ;; esac
rm -rf "$package"
mkdir -p "$package"
copy() {
    mkdir -p "$package/$(dirname "$1")"
    cp -R "$archive/$1" "$package/$1"
}
if [[ -d "$archive" ]]; then
    for report in "$archive"/build/ci/*.junit.xml; do
        if [[ -f "$report" ]]; then
            copy "build/ci/${report##*/}"
        fi
    done
    for path in "${allowed[@]}"; do
        if [[ -e "$archive/$path" ]]; then
            copy "$path"
        fi
    done
fi
[[ -n "$(find "$package" -type f -print -quit)" ]] ||
    fail "nothing to publish: $archive holds no JUnit report or SBOM. Check that Build and Test ran and archived its files."

command -v az >/dev/null 2>&1 ||
    fail "this agent has no Azure CLI (az). Install it on the agents labelled azure-cli."
az extension show --name azure-devops --output none >/dev/null 2>&1 ||
    fail "the Azure CLI on this agent lacks the azure-devops extension. Install it with az extension add --name azure-devops."

scope=(--scope organization)
[[ -z "$project" ]] || scope=(--project "$project" --scope project)
count=$(find "$package" -type f | wc -l | tr -d ' ')
printf 'Publishing %s files as %s %s to feed %s.\n' "$count" "$name" "$version" "$feed"
set +e
az artifacts universal publish --organization "$organization" "${scope[@]}" --feed "$feed" \
    --name "$name" --version "$version" --path "$package" \
    --description "Crux CI files of commit $GIT_COMMIT, Jenkins build $BUILD_NUMBER" --only-show-errors
status=$?
set -e
((status == 0)) ||
    fail "the publish to Azure Artifacts failed with exit status $status. Read the Azure CLI output above; a version that exists already cannot be published again."
printf 'Published %s %s to feed %s.\n' "$name" "$version" "$feed"
