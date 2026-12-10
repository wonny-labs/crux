# Release record: `<product>` `<product-version>`

A template. Copy this file for each release, fill in every `<placeholder>` and keep the copy with the release bundle. Delete this paragraph from the copy. Nothing here is a Crux commitment: the Product Composition Guide, linked under Release steps, holds the practice, and this file only gives a product the places to record what it did and decided.

Treat the filled-in record as an internal item. Check it for private strings before any part of it goes outward, as for every other item of the bundle.

## Release identity

- Product: `<product>`
- Product version: `<product-version>`
- Release date: `<YYYY-MM-DD>`
- Prepared by: `<role or team>`

## Dependency inventory

List every upstream project of the release: each project in the frozen manifest (`locks/west.frozen.yml`), each product-only module and each delivery that no manifest covers. Fill the table from `west crux-pins` and the frozen manifest, and check the licences against the SBOM. The last column is optional: fill it for an upstream that publishes an end-of-support date, and leave it empty otherwise.

| Project | Source | Pinned revision | Licence | End of support (optional) |
| --- | --- | --- | --- | --- |
| `crux` | `<remote or URL>` | `<commit SHA>` | `<SPDX identifier>` | `<date, or empty>` |
| `zephyr` | `<remote or URL>` | `<commit SHA>` | `<SPDX identifier>` | `<date, or empty>` |
| `<project>` | `<remote or URL>` | `<commit SHA>` | `<SPDX identifier>` | `<date, or empty>` |

## Modified upstreams

Record the route chosen for each upstream that the product changes, and why that route. The routes are the ones that the guide names in its section on modifying third-party code, and the guide calls them provisional:

- Vendor branch, for vendor source delivered to you.
- Commercial edition under a different project name, for a module that Crux pins.
- Soft fork with tagged commits, for a public upstream that goes into a release.
- `west patch`, only for a short-term development check, never for a release.
- Binary-only delivery, in internal git or through `west blobs`, with a hash and a release record.
- Kept outside the checkout, identified by a committed hash list.

| Project | Route | Why this route | Carried-changes record |
| --- | --- | --- | --- |
| `<project>` | `<one route from the list>` | `<reason>` | `<where the list of carried changes is kept>` |

If nothing is modified, replace the table with the sentence "Nothing is modified in this release."

## Vendor kits

Fill this section for each vendor kit that the release compiles, following the recommended, Experimental convention of `docs/vendor-kits.md` in `crux`. If the release compiles no vendor kit, replace the tables with the sentence "No vendor kit is compiled in this release."

Take the line, the delivery and the hash list digest from the configure output of the kit module, and the commit SHA from the frozen manifest. For a kit whose sources are held outside Git, write "sources held outside Git" in the Location column, leave the work tag and the commit SHA empty, and give the archive hash and where the archive is kept in the Receipt column.

| Kit | Kit line | Delivery tag | Work tag | Commit SHA | Hash list digest | Location | Receipt | Licence record |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `<kit>` | `<line>` | `<upstream/delivery>` | `<work/delivery-orgN, or empty>` | `<commit SHA>` | `<SHA-256 printed by the module>` | `<west project, or sources held outside Git>` | `<receipt hash, archive location>` | `<SPDX identifier or LicenseRef, and where the licence text is kept>` |

| Module | Tag | Commit SHA | Kit lines built | Kit lines tested on a board |
| --- | --- | --- | --- | --- |
| `<kit module>` | `<module tag>` | `<commit SHA>` | `<lines>` | `<lines, or none>` |

Licence and identity inputs that no repository holds are recorded by hash only, never as files:

- `<input name>`: expected SHA-256 `<hash>`, found `<hash>`, kept at `<location, readable by role>`

Also record:

- Release build flag set (`-DPRODUCT_RELEASE_BUILD=ON`): `<yes or no>`
- Kit path overrides or extra Zephyr modules in the release build: `<none, or why>`
- Frozen manifest with internal URLs, if the product repository is public: `<where the internal copy is kept>`

## Build environment

Record what the build record does not hold, so that the release can be rebuilt.

- Build image digest: `<container or runner image digest, not a tag>`
- Toolchain archive hash: `<SHA-256 of the SDK or toolchain archive>`
- West, Python and Python dependency lock: `<versions, and the hash of the lock file>`
- Build command, configuration fragments and overlays: `<command, and the hash of each file>`
- Board revision: `<revision>`
- Signing key identifier: `<identifier, never the key>`
- Rebuild identity: `<result of two builds from the frozen manifest in fresh workspaces at different paths: same image hash and firmware identity, or the difference>`

## Support period

The product sets the support period. Crux does not set one for a product, and this template names none.

- Support period: `<set by the product>`
- Decided by: `<role set by the product>`
- Decided on: `<YYYY-MM-DD>`
- Where it is recorded: `<reference to the decision>`

Compare the period with the optional end-of-support column of the dependency inventory.

## Release steps

Follow the release section of the guide at the Crux revision that this release pins. Replace `<crux-revision>` with that tag or commit SHA. Never link a moving branch from a record, because the text behind the link would change under it.

- Guide: `https://github.com/wonny-labs/crux/blob/<crux-revision>/docs/product-composition.md`
- Release section: `https://github.com/wonny-labs/crux/blob/<crux-revision>/docs/product-composition.md#release`

The steps in order, with the one command that each is known by. Tick each step when it is done.

1. [ ] Pin a Crux tag or commit SHA in `west.yml`, and record it below as the Crux revision.
2. [ ] Run `west crux-pins`, so that a failure does not burn a tag.
3. [ ] Freeze the manifest with `west manifest --freeze --active-only`, commit the lock on a release branch and tag it.
4. [ ] In a fresh workspace, initialise from the tagged frozen manifest, run `west update` and run `west crux-pins` again. That first extension command adds `zephyr.base` to `.west/config`, which the build record hashes, so it must come before the capture in step 5. `west config zephyr.base zephyr` writes the same line. Then run the clean-tree check, `crux/scripts/check-release-clean-tree.py --workspace .`, from the release build script.
5. [ ] With mirror rewrites off, capture the build inputs with `crux/scripts/record-build-provenance.py --capture-inputs` before the build. Leave `.west/config` as it is until step 7.
6. [ ] Build with `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`, or record here why another Zephyr release is used on purpose. Then run the clean-tree check again with `--build-dir` for each build folder, before step 7. Record each `--allow-ignored` pattern and why it is needed.
7. [ ] Write the build record with `crux/scripts/record-build-provenance.py`, using the captured inputs.
8. [ ] Write the SBOM with `west spdx` (SPDX 2.3, the input of the release gates) and again with `west spdx --spdx-version 3.0 -s <build>/spdx3` (SPDX 3.0, in its own folder). Check the pair with `crux/scripts/check-spdx-output.py --spdx2 <build>/spdx --spdx3 <build>/spdx3`. A product that ships MCUboot also writes the SBOM of the MCUboot image with `crux/scripts/write-mcuboot-spdx.py --release` and checks it with `crux/scripts/check-mcuboot-spdx.py --release` (guide, "MCUboot image"). The default, with no flag, is a developer SBOM: a forgotten `--release` gives a marked developer document that passes the check without `--release`, and no release gate refuses the marker yet. So pass `--release` to both scripts, here and in a release build script if the product has one. Reduce the SPDX 3.0 set before it goes outward.
9. [ ] Assemble the release bundle and check it with `crux/scripts/check-release-bundle.py`, as described under Bundle contents.
10. [ ] Fill in the revision and the checks below.

## Bundle contents

A release bundle is a folder of text items and one `release-manifest.json` that holds the hash of each other item.

**Hashes only.** A public product repository publishes the SHA-256 of the firmware image, in the release manifest, and nothing more. The image, the `.elf` file and the `.map` file never appear in its bundle, and are never a release asset or a CI artefact. Customers receive the image through a private delivery channel. A bundle of hashes only is allowed, and it is the only form that the provisional checker accepts. What a private product's bundle may hold is an open question of the checker, listed in `docs/release-bundle-checker.md`.

Mark each item as in this bundle, as a hash only, or as not in it.

| Item | Audience | In this bundle? (yes, hash only or no) |
| --- | --- | --- |
| Firmware image | Outward to customers through a private delivery channel only. In a public product repository, its SHA-256 only | `<yes, hash only or no>` |
| `licences/` | Outward | `<yes or no>` |
| Outward SBOM | Outward, reduced by the product from the SPDX 3.0 set | `<yes or no>` |
| `release-manifest.json` | Internal | `<yes or no>` |
| Build record | Internal | `<yes or no>` |
| Lock file | Internal | `<yes or no>` |
| Pin report | Internal | `<yes or no>` |
| Carried-changes list | Internal | `<yes or no>` |
| Full SBOM | Internal, and given to authorities on request. Both forms: SPDX 2.3 in `spdx/` and SPDX 3.0 in `spdx3/` | `<yes or no>` |
| Debug files (`.elf` and `.map`) | Internal only, and never in a public product repository | `<no, or a private location>` |

The manifest follows the schema in `docs/schemas/release-manifest.schema.json` of `crux`, and the checker is `scripts/check-release-bundle.py`. Both are provisional and not frozen before a product's first real release, so their shape can still change. Run the checker as `python3 crux/scripts/check-release-bundle.py <bundle-dir>`. Its limits are in `docs/release-bundle-checker.md`.

Fields that only this product needs go in the `extensions` object of the manifest.

## Release revision

The bundle is only as exact as these values.

- Release tag: `<product repository tag>`
- Product commit: `<commit SHA that the tag points to>`
- Crux revision: `<tag or commit SHA pinned in west.yml>`
- Zephyr revision: `<commit SHA from the frozen manifest>`
- Image SHA-256: `<hash of the firmware image>`
- Firmware identity: `<firmware_identity from the build record>`

A file in the tagged tree cannot name its own commit. Record the product commit in the copy that is kept with the bundle, not in the tagged tree.

## Checks run

Record every check of this release, including those that failed. A check that was skipped or did not run is listed as such with the reason, and is never counted as a pass.

| Check | Command | Result | Run by |
| --- | --- | --- | --- |
| `west crux-pins` | `west crux-pins` | `<result>` | `<person or automation>` |
| Clean-tree check before the build | `crux/scripts/check-release-clean-tree.py --workspace .` | `<result>` | `<release build script>` |
| Clean-tree check after the build | `<command, with each --build-dir and --allow-ignored>` | `<result>` | `<release build script>` |
| Release bundle checker | `<command>` | `<result>` | `<person or automation>` |
| `<check>` | `<command>` | `<result>` | `<person or automation>` |

- Skipped checks and why: `<list, or "none">`
- Checks that did not run and why: `<list, or "none">`

## Vulnerability check

Placeholder. A procedure for checking the dependencies against known vulnerabilities in the SBOM before a release is not defined yet. It is an open item of the Crux platform, tracked in `wonny-labs/crux` issue 301. Record "not run" here until a procedure exists, and do not treat this line as a check.

- Result: `<not run>`
