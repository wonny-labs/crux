# Release

The release flow is a dry run in GitHub Actions
(`.github/workflows/framework.yml`). It builds, assembles the bundle and checks it, and it publishes nothing. No release exists and no tag is made. No Jenkins run is recorded.

The general rules for releasing a product on Crux are in the Crux composition guide, section
"Release": [`docs/product-composition.md`](../product-composition.md).
This page does not copy it. It says only what this repository does.

## Versions

The rules for daily work, such as what `main` carries, are in [CONTRIBUTING.md](../../CONTRIBUTING.md#versions-and-releases),
and the Crux release rules are [ADR-0008](../decisions/0008-versioning-and-release-rules.md). This section restates them for the framework.

- `X.Y.Z-dev` is `main` between releases. `X.Y.Z-rc.N` is a release candidate. `X.Y.Z` is a release.
- A release is explicit. The owner approves it, and it is made in a release task: the release pull request
  drops the suffix in `CRUX_VERSION_PRERELEASE` and `CRUX_VERSION_STRING`. The tag carries release notes;
  no change log is kept (ADR-0008 O8).
- The owner approves the merge of the release pull request. The owner then tags that merge commit
  `vX.Y.Z` with an annotated tag. Tags are never moved.
- Right after a release, `main` moves to the next version in a pull request: `X.(Y+1).0-dev`.
- Only tags of the form `vX.Y.Z` exist. A release candidate is a version string, not a tag.
- Before 1.0.0 (versions `0.Y.Z`), every release from `main` raises the minor number, breaking changes
  included. A patch release `0.Y.(Z+1)` comes only from a release branch `v0.Y.x`, cut from the tag when it
  is needed.
- From 1.0.0, follow [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html): a major number for an
  incompatible change, a minor number for a compatible addition, a patch number for a fix.
- Releases happen when they are needed, not on a calendar.

## The flow

The workflow is `.github/workflows/framework.yml`; its steps are the checks of the job `framework-release` in `scripts/ci/checks.toml`.
It runs by hand (`workflow_dispatch`), in the nightly CI tier and on pull requests that change the workflow, `scripts/framework/release/`, `west.yml` or `scripts/ci/`.

```mermaid
flowchart TD
    A["Tests of the release tools"] --> B["west update, west crux-pins<br/>CONTRACT line, no MISMATCH"]
    B --> C["Freeze the manifest<br/>west manifest --freeze<br/>Mbed TLS group on after the project list check"]
    C --> D["Fresh workspace at another path<br/>from the frozen manifest<br/>west crux-pins again"]
    D --> E["west spdx --init"]
    E --> F["Build the base image<br/>baseline gate required<br/>ROM and RAM reports"]
    F --> G["west spdx"]
    G --> H["Parse the SPDX files<br/>scripts/framework/release/parse_spdx.py"]
    H --> I["Assemble the bundle<br/>scripts/framework/release/assemble_bundle.py"]
    I --> J["Check the bundle and the SPDX hashes<br/>scripts/check-release-bundle.py"]
    J --> K["Print the release manifest"]
    K --> L["Match known vulnerabilities<br/>check the triage records<br/>scripts/framework/release/check_triage.py"]
    L --> M["Scan the SPDX files, informational<br/>nothing is published"]
```

| Step | Tool | What fails the run |
|---|---|---|
| Pins | `west crux-pins` | no `CONTRACT crux` line, or any `MISMATCH` |
| Freeze | `west manifest --freeze` | a manifest west cannot freeze |
| Fresh workspace | `west init --mf`, `west update` | a revision that cannot be fetched |
| Build | `west build` with `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON` | a Zephyr that is not the verified baseline, or a build error |
| SPDX | `west spdx`, then `scripts/framework/release/parse_spdx.py` | a file that does not parse as tag-value SPDX 2.3, or lacks a document header field |
| Bundle | `scripts/framework/release/assemble_bundle.py`, `scripts/check-release-bundle.py` | see below |
| Known vulnerabilities | `scripts/ci/match-vulnerabilities.sh --json`, `scripts/framework/release/check_triage.py` | see "Triage of known vulnerabilities" |

The `rebuild` job of the same workflow (map job `framework-rebuild`) builds the same image twice in two fresh
workspaces at different paths and compares `zephyr.bin` and the `firmware_identity` of the build
(see "Firmware identity").

## What the bundle holds

The bundle holds hashes and identities and nothing else: `release-manifest.json`, the frozen manifest
`west.lock.yml` and the pin report `pins-report.txt`. The manifest follows Crux's one release manifest schema,
`docs/schemas/release-manifest.schema.json` ([fields](../release-bundle-checker.md#the-manifest)). It records
the product version, the release tag, the SDK version (`toolchain_version`), the runner image (`build_image`),
the target, the hash of each bundle item, the SHA-256 of each SPDX file (`spdx_hashes`), the SHA-256 of
`zephyr.bin` (`image_sha256`), the `firmware_identity` and its definition (`identity_algorithm`), and the
security counter (`extensions.security_counter`). `scripts/framework/release/assemble_bundle.py` refuses
metadata of another form than this release uses: version `X.Y.Z+N`, tag `vX.Y.Z`, SDK version `X.Y.Z`, one
runner image name and a security counter of 0 or more. It has no default target.

**The firmware image, `.elf` and `.map` files are never published**: not in the bundle, not as a
CI artefact, not on a release page. One exception: the Jenkins Publish stage may send development images
of the starter image, which contains the framework, to a private internal feed
([Release bundle](../product-release.md#release-bundle), "Policy"). `scripts/check-release-bundle.py` refuses a bundle that holds an image, an
`.elf` or `.map` file, a file that starts like an ELF, an Intel HEX or S-record dump, or an archive,
and an item with an absolute path of a build machine. The framework workflows (`framework-*.yml`)
upload no artefact, and a test (`tests/framework/tooling/test_base_build.py`) fails if one of them starts to; other
Crux workflows upload check reports, logs, screenshots and the web client SBOM.

The SPDX files from `west spdx` stay outside the bundle, because they hold absolute build paths.
`scripts/check-release-bundle.py --spdx-dir` recomputes the hash of each `.spdx` file and fails when a file
differs from `spdx_hashes`, or when a file is missing on either side. How the SPDX files are kept with
the internal release record is not decided, because the framework workflows upload no artefact.

## Firmware identity

`firmware_identity` identifies one build by its target, its image and its resolved configuration, and
not by the path it was built at. The definition, `crux-firmware-identity-v2`, its reasons and its sources are in
the [product composition guide](../product-composition.md#identity). `scripts/firmware_identity.py` is its one
implementation. Every record names the definition next to the value: `identity_algorithm` in the release
manifest, `firmware_identity_algorithm` in a budget measurement. The image identity of health supervision
hashes the same configuration (`framework/cmake/image_identity.cmake`).

A v1 value and a v2 value of the same build differ, so compare only values of the same definition:

- `scripts/check-release-bundle.py --identity-algorithm crux-firmware-identity-v2`, as the release dry run runs
  it, refuses a manifest without `identity_algorithm` (a v1 record) or with another value.
- `scripts/framework/release/rebuild_compare.py` fails on a record of another definition and says that the identities
  cannot be compared. It still compares the `zephyr.bin` hash.
- `provenance.json`, which `scripts/record-build-provenance.py` writes in the release
  dry run, holds v2 and names it in its own `algorithm` field.
- Values recorded before v2, such as the one in `docs/evidence/framework/s2-first-board-run.md`, are v1.

## Triage of known vulnerabilities

`scripts/framework/release/triage.openvex.json` holds one triage record for each known vulnerability that matches the
release SBOM. It is an [OpenVEX](https://github.com/openvex/spec/blob/main/OPENVEX-SPEC.md) document.
The release check `scripts/framework/release/check_triage.py` reads it with the Grype reports of the build. The nightly
check `base-vulnerabilities` only reports and does not read it.

A record covers a match when both of these hold:

- its vulnerability `name`, or one of its `aliases`, is the id of the match or one of Grype's related ids;
- one of its products, or a subcomponent of one, has an `@id` or a `purl`, `cpe23` or `cpe22`
  identifier that equals the purl or a CPE of the matched package. The comparison is exact.

A matched package with no purl, no CPE and no version has nothing to compare, and Grype finds it by its
name alone. Such a match is covered only by a record whose `name` or `aliases` hold the id of the match
itself, with a product or subcomponent whose `@id` is `spdx-package-name:` followed by the exact package
name of the SPDX document, for example `spdx-package-name:utilities`. The prefix cannot begin a purl or a
CPE, so the rule covers no package that has an identifier, a version or another name. It is a rule of
this repository, not of OpenVEX (project-specific workaround). An example is the TF-PSA-Crypto CMake
target `utilities`, which Grype matched to the npm package of the same name.

When several records cover a match, the one with the latest `timestamp` wins. A statement without a
timestamp takes the document timestamp.

| Status of the latest record | Release check |
|---|---|
| no record | fails |
| `under_investigation` | fails |
| `affected` (the release carries it with no fix) | fails |
| two latest records with different statuses | fails |
| `not_affected`, with an OpenVEX `justification` label or an `impact_statement` | passes |
| `fixed` | passes |

An `affected` record still needs an `action_statement`, as OpenVEX requires. Raise the document
`version` with every change.

## Tags

A tag needs the repository owner's approval, given for that tag. Nothing in this repository tags,
creates a GitHub Release or publishes on its own, and no workflow has the permission to: they run with
`contents: read`. The values of the dry run (`PRODUCT_VERSION`, `SECURITY_COUNTER`, `RELEASE_TAG`) are
placeholders for a tag that has not been approved.

## Support

No support period is promised. Only the latest release is supported. See [security.md](security.md) for reporting a
vulnerability.
