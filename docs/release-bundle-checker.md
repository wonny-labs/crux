# Release bundle schema and checker

Status: **PROVISIONAL, a first shape.** The schema and the checker are not frozen before a product's first real release, and nothing here is a compatibility promise. This page authorises no tag, no publication, no release and no hardware operation, and nothing ran on a board or in a Zephyr build.

The [release bundle section](product-release.md#release-bundle) of Releasing a product links this document and names the schema and the checker below as the provisional ones for the release bundle. This document records the first schema and the first checker. The checker is adapted from `release/check_bundle.py` of the former separate framework repository (commit `f03dc79`, Apache-2.0), so that the platform and its products share one checker. The framework's release flow runs this checker on the bundles that `scripts/framework/release/assemble_bundle.py` writes.

## Result

| What | Where | State |
| --- | --- | --- |
| Manifest schema, version 1 | [`docs/schemas/release-manifest.schema.json`](schemas/release-manifest.schema.json) | Provisional |
| Checker | [`scripts/check-release-bundle.py`](../scripts/check-release-bundle.py) | Provisional |
| Tests | `tests/build/test_release_bundle.py`, run by the existing `python3 -m unittest discover -s tests/build` step of the Host workflow | Run in the Host workflow |
| Assembler of the framework's release | [`scripts/framework/release/assemble_bundle.py`](../scripts/framework/release/assemble_bundle.py), tests in `tests/framework/tooling/test_bundle.py` | Provisional |
| `west crux-pins` output as a bundle item, template step | | **Not built** ([list](#not-built)) |

Run the checker on a bundle folder:

```sh
python3 scripts/check-release-bundle.py <bundle-dir> [--private-strings <file>] [--schema <file>] \
    [--spdx-dir <folder>] [--identity-algorithm <name>]
```

`--spdx-dir` compares `spdx_hashes` with the `.spdx` files of that folder. `--identity-algorithm` refuses a manifest that names another `identity_algorithm`. The framework's release dry run gives both.

It exits 0 for a bundle that may be published, 1 for a refused bundle (one line per problem on standard error) and 2 for a usage error. It only reads.

## The bundle and where the checker stands

A bundle is a folder of text items and one `release-manifest.json` that lists the hash of each other item. It holds hashes and identities, never an image. The checker is the last step before an item leaves the repository.

```mermaid
flowchart LR
    subgraph build[Product build, not part of the checker]
        B[Zephyr example: zephyr.bin, .config, build record] --> A[Assembler: the product's own]
    end
    A --> D[(Bundle folder: text items + release-manifest.json)]
    D --> C{{check-release-bundle.py}}
    S[(release-manifest.schema.json)] --> C
    P[(Private-string list, outside the repository)] -.optional.-> C
    C -->|exit 0| O[May be published]
    C -->|exit 1| R[Refused: one line per problem]
    B -. image and ELF stay out .-> X[Not in a bundle of a public product repository]
```

The assembler sits outside the checker. There is no generic product assembler in this repository: a product writes its own bundle. The framework's release has its own assembler, `scripts/framework/release/assemble_bundle.py`, for the base image. `zephyr.bin`, `.config`, `west.lock.yml` and `west crux-pins` appear in this document only as examples of a Zephyr and west product. The checker requires no west file and names no Zephyr file: a bundle of any text items passes if its manifest and hashes are right.

## The manifest

`additionalProperties` is `false` at the top level and in each `vendor_deliveries` and `replaced_modules` entry, so a typo is refused and a product cannot add a top-level field without a schema change. `bundle_hashes` is a map whose values must be SHA-256. In `extensions`, only `security_counter` is typed, when present; the rest is free-form.

| Field | Required | Form | Zephyr or west specific? | Note |
| --- | --- | --- | --- | --- |
| `schema_version` | Yes | The integer `1` | No | A change that an older checker would misread raises it |
| `identity_algorithm` | Yes | A lower-case name that ends in `-v` and a number | No in the field, **yes in the one known value** | `crux-firmware-identity-v2` is the Zephyr and Kconfig algorithm that `scripts/record-build-provenance.py` records (a test holds the name equal; [definition](product-composition.md#identity)). A bundle that names `crux-firmware-identity-v1` holds a value of the earlier definition. A product that does not build with Zephyr names its own, such as `acme-image-v2`. The checker does not recompute the identity, so it loses no check by not knowing the algorithm |
| `product_version` | Yes | SemVer 2.0 in form, pre-release and build metadata allowed (see [heuristics](#what-is-faked-or-heuristic)) | No | `+N` is allowed and not required |
| `release_tag` | Yes | Letters, digits, `.`, `_`, `-` | No | Not tied to `vX.Y.Z`: the guide's own example tag is `product-x-1.2.3` |
| `toolchain_version` | Yes | Letters, digits, `.`, `_`, `-` (the form of `release_tag`) | No | The SDK or toolchain release that built the image, such as a Zephyr SDK version. The former framework repository's manifest still calls this `sdk_version` with an `X.Y.Z` form, and it migrates when it adopts this schema |
| `build_image` | Yes | A container or runner image, or build host, as a name, tag or digest | No | Never a path. |
| `target` | Yes | The build target the product names | No in the field, **yes in the example** | The Zephyr form is a board target, for example `board@rev//variant`. **No default** |
| `bundle_hashes` | Yes | Path inside the bundle to SHA-256 | No | Every item except the manifest |
| `image_sha256` | Yes | SHA-256 | No | The image is not in the bundle |
| `firmware_identity` | Yes | SHA-256 | No | Of the canonical JSON of the identity record that `identity_algorithm` defines |
| `spdx_hashes` | No | File name ending in `.spdx` to SHA-256, at least one entry | No | The SPDX documents stay outside the bundle, because they hold build paths. `--spdx-dir` compares them |
| `vendor_deliveries` | No | List of `project`, `delivery_tag`, `hash_list_sha256`. A delivery tag is one or more segments of letters, digits, `.`, `_` and `-`, separated by `/`, such as the guide's `upstream/1.1.0` or `work/1.0.1-acme1` | Partly: the guide's per-vendor-project record of a west-based product | A product with no vendor project leaves it out |
| `replaced_modules` | No | List of `original`, `replacement` | Partly: the guide's "module replaced under a new name" | A product with no module leaves it out |
| `extensions` | No | Any object | No | The only place for a product's own fields. The checker applies only the form of `security_counter` (an integer of 0 or more) when present, and scans the rest for paths and private strings, as for the rest of the file |

The framework's assembler writes these names. Its options `--sdk-version` and `--runner-image` fill `toolchain_version` and `build_image`, and its security counter goes to `extensions.security_counter`.

Left out on purpose: a support-period field (the wording is an open owner question), the `+N` build suffix as a requirement, a top-level `security_counter` (a product field under `extensions`), and any default target.

## What the checker refuses

The default and only mode is **hashes only**: the bundle never holds an image.

| Refusal | How | Source |
| --- | --- | --- |
| Missing, unreadable or non-object manifest; a schema violation | Subset validator against the schema | Ported, extended |
| A schema node with no `type`, a keyword that does not belong to its type, or a keyword the validator does not know | The node is named and the bundle is refused, so a schema cannot promise more than is checked | **New** |
| An unreadable or missing `--schema` file, or a missing bundle folder | A message, not a traceback | **New** |
| A file with one of `.elf .map .bin .hex .srec .s19 .uf2 .img`, in any case, at any depth | Suffix | Ported |
| A file that starts with the ELF magic | First four bytes | Ported |
| A file whose bytes are the image | SHA-256 equals `image_sha256` | Ported |
| An archive (zip, gzip, bzip2, xz, 7z, zstd) | Leading magic | Ported, zstd new |
| A file that is not UTF-8, or holds a NUL byte | Decoding, then a NUL search | Ported, NUL new |
| Intel HEX or S-record text | Line pattern | Ported |
| A symbolic link, or a file that is not a regular file | `lstat`, no links followed | **New** |
| An absolute path of a build machine | Regular expression, see [heuristics](#what-is-faked-or-heuristic) | Ported, one fix |
| A string from the private-string list | Case-insensitive substring | Ported |
| An item not listed, a listed item that is absent, a hash that differs | `bundle_hashes` against the folder | Ported |
| With `--spdx-dir`: an SPDX file that differs from `spdx_hashes`, one missing on either side, or no `spdx_hashes` | Hashes of the `.spdx` files of the folder | From the framework's copy |
| With `--identity-algorithm`: another `identity_algorithm` | Equality | **New**, replaces the framework copy's fixed value in its schema |

The private-string list is optional. Without it the checker prints a warning on standard error and still exits 0, as the former repository's does.

## What changed from the former repository's checker

| Point | Former repository (`f03dc79`) | Here |
| --- | --- | --- |
| Required fields | 9, including `security_counter` and a `+N` version | 10, none product-specific |
| Schema version, algorithm name | None | `schema_version` and `identity_algorithm` (any `-vN` name; `crux-firmware-identity-v2` is the Zephyr one) |
| SDK field | `sdk_version`, `X.Y.Z` | `toolchain_version`, the form of `release_tag`. The former repository migrates when it adopts this schema |
| Default target | `mimxrt1060_evk@B//qspi` in the assembler and the comparison script | None: `target` is required |
| Unknown top-level field | Refused | Refused, and product fields have `extensions` |
| Schema location | Fixed next to the script | `--schema`, default `docs/schemas/` |
| Schema keywords | Unknown keywords skipped without notice | Unknown keywords, untyped nodes and keywords of the wrong type refused. `const`, `enum`, `items` and the `array` type added |
| Compiler-flag form of the path scan | `(?<=-[A-Za-z])` matched the end of a name such as `product-x/build/app` | Must start a word. `product-x/build/app` passes. This is a false positive that the former repository's pattern has, found by a test here. It was **not** reported or changed there |
| Symbolic links | Followed | Refused |

Not ported: the assembler (`assemble_bundle.py`, which imports a budget collector and defaults the target), the rebuild comparison (`rebuild_compare.py`) and the former repository's workflow. Its manifests do **not** pass this schema as they are (no `schema_version` or `identity_algorithm`, product fields at the top level, other names). That follows from reading both schemas. It was not run, and nothing was changed in the former repository.

## Decisions

| Decision | By | Reason |
| --- | --- | --- |
| Hashes only is the default, and there is no flag for an "included" mode | Owner, public repositories carry no image, `.elf` or `.map` | A mode that allows images is added when a private product needs it, with its own review |
| No support-period field | Owner | The wording is open |
| `security_counter` and the `+N` suffix are product extensions | Owner | A product, not the platform, decides them |
| The private-string list stays optional, with a warning | Owner | As in the former repository |
| Schema and checker are provisional | Owner | Not frozen before a product's first real release |
| `release_tag`, `product_version` and `build_image` are looser than the former repository's | Author | The guide's example tag is not `vX.Y.Z`, and a container image is not a runner name. Recorded for review |
| `extensions` is an open object; only `security_counter` is typed, when present | Author | The smallest way to keep the top level strict. Its other content is not validated |
| `schema_version` is a fixed value. `identity_algorithm` is a pattern, not a list | Author, after an independent review | One schema version exists, and a checker that does not know it refuses it. A product without Zephyr must be able to name its own algorithm, and the checker never recomputes an identity, so a pattern loses no check |
| `sdk_version` becomes `toolchain_version`, and `target` and `build_image` are described without Zephyr | Author, after an independent review | So that a product with no west or Zephyr can reuse the format. Strictness is unchanged: unknown fields are refused |
| `firmware_identity` is the digest, not the record | Author | The record's `image_sha256` is already a field, and the digest is what `firmware_digest` in the build record script gives |
| Refuse symbolic links and NUL bytes | Author | Every item is text, and a link could pull in a file from outside the folder |

## What is built

- The schema, the checker and the tests that are listed under [Result](#result). The tests write their bundles by hand and take the firmware identity from the real `firmware_identity` and `firmware_digest` functions of `scripts/record-build-provenance.py`.
- The tests were written first. They failed against a missing script (one import error), then against a stub that accepted every bundle (94 failures and 6 errors across the first 57 tests), and passed against the checker. Two groups of cases came later and were each run red before their code: the NUL byte (one failure) and the stricter schema nodes (six failures, two errors). The path-flag fix came from a failing test (`product-x/build/app`), and its extra flag cases would also pass against the source pattern. The identity-algorithm, toolchain and target changes that followed an independent review were run red first too (32 failures and 1 error of 68 tests, then green). The PR records the commands and counts.

## What is faked or heuristic

- **The path scan is a pattern, not a proof.** It looks for a fixed list of system roots after a slash at the start of a word or after a compiler flag, for Windows drive and UNC paths and for `file://`. Measured on this checker, these forms **pass**: `/Applications/x/y`, `/Library/x/y`, `/System/x/y`, `/lib/x/y`, `/bin/x/y`, `/work/app/src`, `/workspace/app/x`, `/runner/work/x`, `/sdk/zephyr/x`, `~/work/app/x`, `C:Users\x`, `//Users/x/y`, `/Users\x\y`, a lower-case `/users/x/y` and a percent-encoded path. A path with only the root and no further part, such as `/home`, passes too.
- **Hashes show integrity, not origin.** The manifest is not signed. Anyone who can edit the folder can edit the manifest and the hashes together. Signing is not part of the checker.
- **The identity is not recomputed.** The image is not in the bundle, so the checker only checks that `firmware_identity` has the form of a SHA-256. Recomputing it needs the build directory, as the former repository's comparison script does.
- **The "no image" rules are structural.** An image that is valid UTF-8 without a NUL byte, is not byte-equal to `image_sha256`, and has no listed suffix passes. So does an image that is encoded as text, for example in base64. The path and private-string scans read text only.
- **The schema validator is a subset.** It applies `type` (object, string, integer, array), `required`, `properties`, `additionalProperties`, `minProperties`, `propertyNames`, `pattern`, `minimum`, `const`, `enum` and `items`. It is not a JSON Schema implementation. `pattern` uses Python regular expressions. The SemVer pattern accepts leading zeros and empty identifiers, such as `1.2.3-rc..1`, which SemVer does not.
- **A custom `--schema` is checked for keywords, not for their values.** A non-string `pattern`, an invalid regular expression or a non-list `required` ends in a traceback (exit 1, never a pass), and a string-valued `enum` is read as a substring test. The shipped schema is not affected.
- **Nothing checks that `vendor_deliveries` names are unique** or that a `replaced_modules` replacement exists in the lock file.

## What is untested

- A real product bundle. The tests use invented items. A real build record, SBOM or licence set may contain a form that the path scan refuses or a text that the private-string list matches, and none was tried.
- Windows (symbolic links and path forms), and Python versions other than 3.9 and 3.12 on macOS. The Host workflow has not run these tests on those systems.
- Large items: the checker reads each item into memory.
- Whether the guide's table and this checker agree for a private product: see [open questions](#open-owner-questions).

## Not built

| Item | Needs |
| --- | --- |
| Whether and how to split the guide's bundle table into public product repositories (hashes only) and private products, see [open question 1](#open-owner-questions) | Owner decision |
| `west crux-pins` output and the build record as bundle items, and a bundle step in `templates/product`. The pin report stays an optional item: the checker never requires it, and a product without west leaves it out | Approval |
| An "included" mode for a private product, if one needs the image inside its bundle | A private product and its own review |
| Recompute `firmware_identity` from a build directory in this checker. `scripts/framework/release/rebuild_compare.py` already does it | Approval |
| Widen the path roots and make the match case-insensitive, with a measured false-positive check on a real bundle | A real bundle |
| A CI step that checks a sample bundle in a product's workflow | A workflow change under `.github/`. The unit tests already run in the Host workflow |

## Open owner questions

1. **The guide's table and hashes only.** The guide lists the firmware image as outward and `zephyr.elf` and `zephyr.map` as internal-only debug files, in the same bundle table. Under hashes only, a public product repository keeps none of the three in a bundle. Should the guide's table be split into "public product repository" (hashes only) and "private product" (the current table), and when does the second need a checker mode?
2. **The support-period wording**, left out of the schema as decided.
3. **Whether `release_tag` should be fixed to one form.** It is loose here. A fixed form such as `vX.Y.Z` would reject the guide's own `product-x-1.2.3`.
