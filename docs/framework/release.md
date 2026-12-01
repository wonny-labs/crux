# Release

Status: no release exists and no tag has been made. The release flow is a dry run in GitHub Actions
(`.github/workflows/framework-release.yml`). It builds, assembles the bundle and checks it, and it publishes nothing. No Jenkins run is recorded.

The general rules for releasing a product on Crux are in the Crux composition guide, section
"Release": [`docs/framework/product-composition.md` at the pinned revision `bf9a0bb1`](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/product-composition.md).
This page does not copy it. It says only what this repository does.

## Versions

The rules for daily work, such as what `main` carries, are in [CONTRIBUTING.md](contributing.md#versions-releases-and-tags).
This section holds the release rules.

- `X.Y.Z-dev` is `main` between releases. `X.Y.Z-rc.N` is a release candidate. `X.Y.Z` is a release.
- A release is explicit. The owner approves it, and it is made in a release task: the release pull request
  drops the suffix in `CRUX_FWK_VERSION_PRERELEASE` and `CRUX_FWK_VERSION_STRING`, and moves the
  CHANGELOG entries under the release number.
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

The workflow is `.github/workflows/framework-release.yml`; its steps are the checks of the job `release` in `scripts/framework/ci/checks.toml`.
It runs by hand (`workflow_dispatch`), in the nightly CI tier and on pull requests that change the workflow, `scripts/framework/release/`, `west.yml` or `scripts/framework/ci/`.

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
    I --> J["Check the bundle and the SPDX hashes<br/>scripts/framework/release/check_bundle.py"]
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
| Bundle | `scripts/framework/release/assemble_bundle.py`, `scripts/framework/release/check_bundle.py` | see below |
| Known vulnerabilities | `scripts/framework/ci/match-vulnerabilities.sh --json`, `scripts/framework/release/check_triage.py` | see "Triage of known vulnerabilities" |

A second workflow, `.github/workflows/framework-rebuild.yml`, builds the same image twice in two fresh
workspaces at different paths and compares `zephyr.bin` and the `firmware_identity` of the build
(see "Firmware identity").

## What the bundle holds

The bundle holds hashes and identities and nothing else: `release-manifest.json` (schema in
`scripts/framework/release/release-manifest.schema.json`), the frozen manifest `west.lock.yml` and the pin report
`pins-report.txt`. The manifest records the product version, the security counter, the release tag,
the SDK version, the runner image, the target, the hash of each bundle item, the SHA-256 of each SPDX
file (`spdx_hashes`), the SHA-256 of `zephyr.bin`, the `firmware_identity` and its definition
(`firmware_identity_algorithm`).

**The firmware image, `.elf` and `.map` files are never published**: not in the bundle, not as a
CI artefact, not on a release page. `scripts/framework/release/check_bundle.py` refuses a bundle that holds an image, an
`.elf` or `.map` file, a file that starts like an ELF, an Intel HEX or S-record dump, or an archive,
and an item with an absolute path of a build machine. No workflow in this repository uploads an
artefact, and a test (`tests/framework/tooling/test_base_build.py`) fails if one starts to.

The SPDX files from `west spdx` stay outside the bundle, because they hold absolute build paths.
`scripts/framework/release/check_bundle.py --spdx-dir` recomputes the hash of each `.spdx` file and fails when a file
differs from `spdx_hashes`, or when a file is missing on either side. How the SPDX files are kept with
the internal release record is not decided, because no workflow uploads an artefact.

## Firmware identity

`firmware_identity` identifies one build by its target, its image and its resolved configuration, and
not by the path it was built at. This repository records the definition `crux-firmware-identity-v2`,
and every record names it in `firmware_identity_algorithm`. `scripts/framework/budgets/collect.py` computes it.

The identity is the SHA-256 of the JSON object below, with sorted keys and the separators `,` and `:`:

- `algorithm`: `crux-firmware-identity-v2`;
- `target`: the board target, such as `mimxrt1060_evk@B//qspi`;
- `image_sha256`: the SHA-256 of `zephyr.bin`;
- `configuration_sha256`: the SHA-256 of the mapped configuration, made from `.config` in two steps:
  1. Remove blank lines and comment lines, but keep the `# CONFIG_X is not set` lines. End every kept
     line with a line feed.
  2. In the whole result, replace every `"<workspace>/` with `"WEST_TOPDIR/`, then every
     `"<workspace>"` with `"WEST_TOPDIR"`. This applies after any double quote, also an escaped quote
     inside a value. The workspace path stays everywhere else.

`<workspace>` is the `west` `topdir` that `west build` writes into `build_info.yml` in the build
directory, without trailing `/` characters. If nothing is left of it, nothing is replaced. A build
without a `topdir` is refused, and no record holds the path.

Why not `crux-firmware-identity-v1`, the definition that Crux's `scripts/framework/record-build-provenance.py` recorded before v2:
it hashes the configuration with its paths. Zephyr's Mbed TLS module sets
`TF_PSA_CRYPTO_MODULE_DIR` and `TF_PSA_CRYPTO_DISPATCH_DIR` to absolute paths in the workspace, and a
configuration file cannot change them, so a v1 value differs between workspaces. v2 replaces only the workspace prefix: another module
path, or a path outside the workspace, still gives another identity. The image identity of health
supervision hashes the same configuration.

The pinned Crux records the same definition, `crux-firmware-identity-v2`, in `scripts/framework/record-build-provenance.py`
([wonny-labs/crux#633](https://github.com/wonny-labs/crux/pull/633)), so the name means the same bytes in both repositories.

Industry practice (Zephyr sources at the pinned revision `41d10b59`, v4.5.0):

- Path normalisation: documented practice
  ([reproducible-builds.org, "Build path"](https://reproducible-builds.org/docs/build-path/)).
- The token `WEST_TOPDIR`: Zephyr convention, not a standard. Zephyr's
  [`CMakeLists.txt`](https://github.com/zephyrproject-rtos/zephyr/blob/41d10b59730406bbab4ca9f1fbbe9e96aafb4966/CMakeLists.txt) uses it
  only in `-fmacro-prefix-map`, when `CONFIG_BUILD_OUTPUT_STRIP_PATHS` is set.
- The workspace path from `west.topdir` in `build_info.yml`: documented but optional (Zephyr
  [`build.py`](https://github.com/zephyrproject-rtos/zephyr/blob/41d10b59730406bbab4ca9f1fbbe9e96aafb4966/scripts/west_commands/build.py),
  [`build-schema.yaml`](https://github.com/zephyrproject-rtos/zephyr/blob/41d10b59730406bbab4ca9f1fbbe9e96aafb4966/scripts/schemas/build-schema.yaml)
  and [`llext-edk.cmake`](https://github.com/zephyrproject-rtos/zephyr/blob/41d10b59730406bbab4ca9f1fbbe9e96aafb4966/cmake/llext-edk.cmake)).
- The algorithm name in the record: documented practice
  ([RFC 7696, section 2.1](https://www.rfc-editor.org/rfc/rfc7696#section-2.1)).
- Mapping the paths in a configuration hash, the name `crux-firmware-identity-v2`, and refusing a build
  without a workspace path: project-specific workaround.

A v1 value and a v2 value of the same build differ, so compare only values of the same definition:

- `scripts/framework/release/check_bundle.py` refuses a manifest without `firmware_identity_algorithm` (a v1 record) or
  with another value.
- `scripts/framework/release/rebuild_compare.py` fails on a record of another definition and says that the identities
  cannot be compared. It still compares the `zephyr.bin` hash.
- `scripts/framework/pin_evidence.py` writes the definition next to the value; a release log without one is a v1
  value.
- `provenance.json`, which the pinned Crux's `scripts/framework/record-build-provenance.py` writes in the release
  dry run, holds v2 and names it in its own `algorithm` field.
- Values recorded before v2, such as the one in `docs/framework/findings/s2-first-board-run.md`, are v1.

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

No support period is promised. Only the latest release is supported. See `SECURITY.md` for reporting a
vulnerability.
