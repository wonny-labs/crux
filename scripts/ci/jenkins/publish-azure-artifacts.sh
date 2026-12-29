#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Jenkins only, provisional: sends the JUnit reports and SBOMs that one build archived, and its
# development images when their package is named, to an internal Azure Artifacts development feed as
# Universal Packages, in the Publish stage of the root Jenkinsfile (docs/ci.md#azure-artifacts).
#
#   scripts/ci/jenkins/publish-azure-artifacts.sh ARCHIVE IMAGES
#
# ARCHIVE holds the build's archived files at their archive paths; the Jenkinsfile copies them there.
# Only the allowed files below are copied into a fresh package folder, build/publish/package, and
# published: the check logs, the SonarCloud files and build/ci/ci-image.txt can carry agent paths,
# site URLs and the registry address, so they stay in Jenkins. The SBOMs go out as the build wrote
# them, and can also hold absolute build paths and internal repository URLs: this is acceptable only
# in the private development feed, and they must be checked before they leave it.
# IMAGES holds the output of scripts/ci/jenkins/build-dev-image.sh. It is read only when
# CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE is set, and then goes out as a second package.
# Each package holds SHA256SUMS, the hash of each other file; after the publish the script downloads
# the package again and compares every file with that list.
# It publishes only from a build of the main branch (BRANCH_NAME main, no CHANGE_ID).
# The version of both packages is <version.h>-dev.<UTC time>.g<first 8 hex digits of GIT_COMMIT>,
# which is lowercase SemVer 2.0 without build metadata, as Universal Packages require, and always a
# pre-release; the description names the full commit and the Jenkins build.
#
# Settings (environment variables):
#   CRUX_AZURE_ARTIFACTS_ORGANIZATION  the organisation URL, https://dev.azure.com/<organisation> or
#                                      https://<organisation>.visualstudio.com
#   CRUX_AZURE_ARTIFACTS_PROJECT       the project of a project-scoped feed; empty for a feed of the
#                                      organisation
#   CRUX_AZURE_ARTIFACTS_FEED          the feed name
#   CRUX_AZURE_ARTIFACTS_PACKAGE       the package name of the reports and SBOMs
#   CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE the package name of the development images; empty: no images
#   AZURE_DEVOPS_EXT_PAT               the token, from the Jenkins secret text credential named by
#                                      CRUX_AZURE_ARTIFACTS_CREDENTIALS; the Azure CLI reads it from
#                                      the environment
#   BRANCH_NAME, CHANGE_ID, BUILD_NUMBER, GIT_COMMIT  set by Jenkins
set -euo pipefail
doc=docs/ci.md#azure-artifacts
if [[ $# -ne 2 ]]; then
    printf 'Usage: %s ARCHIVE IMAGES (settings come from the environment). See %s.\n' "$0" "$doc" >&2
    exit 2
fi
archive=$1
images=$2
package=build/publish/package
image_package=build/publish/image-package
check=build/publish/check
# The archive paths that the package holds: the JUnit reports and the SBOMs of docs/ci.md#archived-files.
allowed=(build/base/spdx build/zephyr/core-product/spdx build/zephyr/core-product/spdx3 web/crux-web.cdx.json)
# The files of the image package. An ELF, a map or a key never goes out with them.
image_files=(app.signed.bin mcuboot.bin README.txt)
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
image_name=${CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE:-}

# The token goes to this address, so only the two forms of an Azure DevOps Services organisation pass.
organization_name='[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?'
organization_rule="^https://(dev\\.azure\\.com/$organization_name|$organization_name\\.visualstudio\\.com)/?\$"
[[ "$organization" =~ $organization_rule ]] ||
    fail "CRUX_AZURE_ARTIFACTS_ORGANIZATION is not an Azure DevOps organisation URL; set it to https://dev.azure.com/<organisation> or https://<organisation>.visualstudio.com." 2
# Universal Package names: lowercase, start and end with a letter or digit, only letters, digits and
# non-consecutive dashes, underscores or periods.
name_rule='^[a-z0-9]+([-_.][a-z0-9]+)*$'
check_name() {
    [[ "$2" =~ $name_rule ]] ||
        fail "$1 is $2; use lowercase letters and digits, separated by single dashes, underscores or periods." 2
}
check_name CRUX_AZURE_ARTIFACTS_PACKAGE "$name"
if [[ -n "$image_name" ]]; then
    check_name CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE "$image_name"
    [[ "$image_name" != "$name" ]] ||
        fail "CRUX_AZURE_ARTIFACTS_IMAGE_PACKAGE and CRUX_AZURE_ARTIFACTS_PACKAGE are both $name; give the images a package name of their own." 2
fi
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
# The time, not the build number, makes the version unique: a feed never takes a version again, and a
# re-created Jenkins job counts its builds from 1.
time=$(date -u +%Y%m%d%H%M%S)
time_rule='^[1-9][0-9]{13}$'
[[ "$time" =~ $time_rule ]] || fail "date printed '$time' and not a UTC time. Check the date command of this agent." 2
version="$version-dev.$time.g${GIT_COMMIT:0:8}"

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
if [[ -n "$image_name" ]]; then
    rm -rf "$image_package"
    mkdir -p "$image_package"
    for file in "${image_files[@]}"; do
        [[ -f "$images/$file" ]] ||
            fail "$images holds no $file. Read the output of scripts/ci/jenkins/build-dev-image.sh in this stage."
        cp "$images/$file" "$image_package/$file"
    done
fi

command -v az >/dev/null 2>&1 ||
    fail "this agent has no Azure CLI (az). Install it on the agents labelled azure-cli."
az extension show --name azure-devops --output none >/dev/null 2>&1 ||
    fail "the Azure CLI on this agent lacks the azure-devops extension. Install it with az extension add --name azure-devops."

scope=(--scope organization)
[[ -z "$project" ]] || scope=(--project "$project" --scope project)
feed_options=(--organization "$organization" "${scope[@]}" --feed "$feed")

# Publishes folder $2 as package $1, then downloads it and compares every file.
publish() {
    local name=$1 folder=$2 what=$3 sums count status=0
    # Written outside the folder first, so that the list does not name itself.
    sums=$(cd "$folder" && find . -type f -exec sha256sum {} + | LC_ALL=C sort -k 2)
    printf '%s\n' "$sums" > "$folder/SHA256SUMS"
    count=$(find "$folder" -type f | wc -l | tr -d ' ')
    printf 'Publishing %s files as %s %s to feed %s.\n' "$count" "$name" "$version" "$feed"
    az artifacts universal publish "${feed_options[@]}" --name "$name" --version "$version" --path "$folder" \
        --description "Crux $what of commit $GIT_COMMIT, Jenkins build $BUILD_NUMBER" --only-show-errors || status=$?
    ((status == 0)) ||
        fail "the publish to Azure Artifacts failed with exit status $status. Read the Azure CLI output above; a version that exists already cannot be published again."
    rm -rf "$check"
    mkdir -p "$check"
    az artifacts universal download "${feed_options[@]}" --name "$name" --version "$version" --path "$check" \
        --only-show-errors || status=$?
    ((status == 0)) ||
        fail "$name $version was sent but could not be downloaded again (exit status $status). Read the Azure CLI output above and do not use this version."
    (cd "$check" && sha256sum -c "$repo/$folder/SHA256SUMS" > /dev/null) ||
        fail "the downloaded $name $version differs from what this build published. Do not use this version."
    printf 'Published %s %s to feed %s.\n' "$name" "$version" "$feed"
}

publish "$name" "$package" 'CI files'
if [[ -n "$image_name" ]]; then
    publish "$image_name" "$image_package" 'development images (never program them)'
fi
