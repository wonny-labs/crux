# Releasing a product

This how-to is for a product team that releases firmware built on Crux.
It shows how to freeze the manifest, build in a fresh workspace, record the build and assemble the release bundle.
The firmware identity and the SBOM are defined in the [Product Composition Guide](product-composition.md#identity).
This practice is adopted but provisional until the first products have tried it. No product release has been made with it. A product that boots through MCUboot builds and signs as [Signed release with sysbuild and MCUboot](#signed-release-with-sysbuild-and-mcuboot) says; signing has been tried only with MCUboot's development key, never with a product key. What was run is in the guide's [Limits](product-composition.md#limits).

## Release preflight

Check these points before you freeze, tag or build a release.
Each one restates a requirement that its linked source holds.

1. **Release record.** Copy the product's [release record checklist](../templates/product/RELEASE.md) for this release and fill it in as you go.
   Its release steps link this guide at the Crux revision that the release pins.
2. **Crux pin.** `west.yml` pins Crux by a tag or a full commit SHA, never a branch.
   The build record refuses a branch pin ([Keeping the Crux pin current](product-dependencies.md#keeping-the-crux-pin-current)).
3. **Pin state.** `west crux-pins` reports no `MISMATCH` in the release workspace ([`west crux-pins`](product-composition.md#west-crux-pins)).
4. **Product build.** The release configuration meets the template's [product-build requirements](../templates/product/README.md#make-a-product-build), not the development configuration in `app/prj.conf`.
5. **CI gate.** The product's own CI runs the Crux checks and keeps the results ([Who owns what](product-composition.md#who-owns-what)), including the [whole-repository include check](../templates/product/README.md#check-the-whole-product-repository).
6. **SBOM prerequisites.** The build sets `CONFIG_BUILD_OUTPUT_META`, which the template sets, and the workspace has the Python package `spdx-python-model` for SPDX 3.0 ([SBOM](product-composition.md#sbom)).

## Before you ship

Crux's defaults suit development, not a shipped device. Decide each point below for the product before the first release; the linked page holds the fact and its evidence.

1. **Listener addresses.** The web and SSH listeners bind to every address unless the composition sets one ([What you get, and what is not built](management-in-a-product.md#what-you-get-and-what-is-not-built), row "Interface binding"). A framework image with network settings is different: its web listener takes the saved or default address.
2. **TLS certificate.** The `native_sim` test compositions under `tests/native/` serve the test certificate, which must never ship; the product installs its own, and a framework image generates a self-signed one ([Security assumptions](secure-management-review.md#security-assumptions-of-a-product-composition)).
3. **Credential store.** The credential store is not confidential ([Security assumptions](secure-management-review.md#security-assumptions-of-a-product-composition)).
4. **Debug port and serial downloader.** On the RT1060-EVKB, debug is not locked ([threat model](secure-boot-and-update-review.md#8-threat-model-summary-and-assumptions)). The ROM serial downloader stays reachable, and removing it or fixing the boot configuration in fuses is a product choice ([per-board inputs](boot-porting-rt1062.md#3-what-must-be-re-derived-or-measured-per-board), row "Boot mode and serial downloader access").
5. **Boot profile.** The [boot profile check](../tests/suites.md#boot-profile-check) confirms that a product's boot composition keeps signature validation on and leaves out development entry points. The `qualification` profile also asks for two trusted keys and MCUboot's fault-injection hardening at medium. The profile for shipped units is `shipping`; read [its limits](boot-overview.md#boot-profiles). A shipped build with serial recovery cannot pass now: the check refuses `shipping-with-serial-recovery` until the zcbor pin in `west.yml` moves. No CI job runs the check ([What stays out](boot-emmc-boot-path.md#what-stays-out)).

Checks that exist today:

- A script checks that a release image has no RTT ([check](rtt-development-console.md#check-that-a-release-image-has-no-rtt)).
- The eMMC image tool refuses a bootloader that trusts a published MCUboot test key ([Signing key](boot-emmc-boot-path.md#signing-key)).
- A script verifies the HAB signature of a HAB-signed first-stage image against the expected SRK hash, independently of the signing tool. Run it as the last step before such an image is handed on ([Verify the signature independently](boot-hab-signing.md#5-verify-the-signature-independently)). The expected hash comes from the product's fuse record, which does not exist yet.
- A script refuses a sysbuild build whose resolved configuration has unsafe secure-boot settings. Run it on the release build; no CI job does ([check](../tests/suites.md#secure-boot-settings-and-hab-signing-checks)).

## Release flow

Release from a fresh workspace and a frozen manifest. West does not update a project's git remote when a manifest URL changes, so a reused workspace can record an old location.

```mermaid
flowchart TD
    P["west crux-pins, so that a failure does not burn a tag"] --> A["Freeze: west manifest --freeze --active-only"]
    A --> B["Commit the lock on a release branch, then tag it"]
    B --> C["Fresh workspace: west init --mf"]
    C --> D["west update, with mirror rewrites active"]
    D --> E["west crux-pins"]
    E --> T["Clean-tree check"]
    T --> F["Rewrites off: capture inputs, west build with the Zephyr gate required"]
    F --> U["Clean-tree check with the build folder"]
    U --> G["scripts/record-build-provenance.py --repo"]
    G --> H["west spdx: SPDX 2.3 and SPDX 3.0, then check-spdx-output.py"]
    H --> I["Assemble the release bundle"]
```

Freeze with `--active-only`, because plain `--freeze` fails when a declared optional project is not cloned.

```sh
west crux-pins
mkdir -p product-x/locks
west manifest --freeze --active-only > product-x/locks/west.frozen.yml
git -C product-x switch -c release/1.2
git -C product-x add locks/west.frozen.yml
git -C product-x commit -m "build: lock the manifest for 1.2.3"
git -C product-x tag -a product-x-1.2.3 -m "product-x 1.2.3"
git -C product-x push origin release/1.2 product-x-1.2.3
```

Build in a fresh workspace. Replace `<board>` with your board target.

```sh
west init -m https://git.example/scm/acme/product-x --mr product-x-1.2.3 \
    --mf locks/west.frozen.yml release-1.2.3
cd release-1.2.3
# Python writes no bytecode into the source trees, so the clean-tree check needs no exception for it.
export PYTHONDONTWRITEBYTECODE=1

# Mirror rewrites, if you use them, are active for this one command.
GIT_CONFIG_GLOBAL="$HOME/mirror.gitconfig" west update
west crux-pins
python3 crux/scripts/check-release-clean-tree.py --workspace .

python3 crux/scripts/record-build-provenance.py --repo product-x --workspace . \
    --capture-inputs product-x/build/inputs.json
west build -b <board> -d product-x/build/app product-x/app -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON
west build -d product-x/build/app -t rom_report
west build -d product-x/build/app -t ram_report
python3 crux/scripts/check-release-clean-tree.py --workspace . \
    --allow-ignored build/inputs.json --build-dir product-x/build/app
python3 crux/scripts/record-build-provenance.py --repo product-x --workspace . \
    --build-dir product-x/build/app --target <board> --inputs product-x/build/inputs.json
west spdx -d product-x/build/app
west spdx -d product-x/build/app --spdx-version 3.0 -s product-x/build/app/spdx3
python3 crux/scripts/check-spdx-output.py --spdx2 product-x/build/app/spdx --spdx3 product-x/build/app/spdx3
```

- **West configuration.** The build record hashes `.west/config`. The first time that west runs an extension command in a workspace, such as `west crux-pins`, it adds `zephyr.base` to that file, whichever extension command runs first, `west build` included. A capture taken before that command and a record taken after it then differ, and the record stops with "Source or workspace inputs changed during verification". Run `west crux-pins` before the capture, as above. `west update` and `west list` leave the file unchanged. `west config zephyr.base zephyr` writes the same line when the project named `zephyr` has the path `zephyr`.
- **Zephyr gate.** On its own the [baseline gate](product-composition.md#zephyr-baseline-gate) warns and the build continues. A release passes `-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`, so another Zephyr release or an unreadable version stops the build. A release that uses another Zephyr on purpose leaves the option out and records why.
- **Mirror rewrites.** `url.<base>.insteadOf` rules belong in a separate Git configuration file that is used only for `west update`. If the rules are active at build time, modules are marked `-off` and the SBOM records the mirror location.
- **Pinned workspace.** The build record resolves each project's revision in its checkout, so it fails on a workspace that follows `revision: main`. Run it on the frozen workspace.
- **Build directory.** The record refuses a build directory outside `--repo`. The template's `.gitignore` keeps `build/` out of the source tree the record hashes.
- **Container recipe.** `--devcontainer DIR` names the recipe. By default the record uses `<repo>/.devcontainer` if present, otherwise Crux's own. It records a recipe only for a build inside a container. A build of Crux itself, with neither `--repo` nor `--devcontainer`, stops without its recipe and writes no record.
- **Lock file.** The record's `west_manifest_sha256` is the hash of `west.yml`, not of the lock. The lock is covered by the source snapshot, and `west_projects` lists each commit.
- **Toolchain.** West has no field for it. Pin it through the SDK version and container image recorded in the bundle.

## Clean-tree check

`scripts/check-release-clean-tree.py` stops a release build when a source tree in the workspace differs from its commit. It is needed because Zephyr marks a module `-dirty` in `zephyr.meta` only from `git diff-index --quiet HEAD`, which does not see untracked files (`scripts/zephyr_module.py`, read at Zephyr v4.4.0 and at v4.5.0, the release that Crux pins). A new source file, Kconfig fragment or overlay would reach the image unmarked.

Put both runs in the product's release build script, at the places that the [Release flow](#release-flow) commands show, so that nobody can skip them. Crux ships no product release script. Crux's own framework release does not run this check yet.

1. **Before the build:** after `west crux-pins` and before `--capture-inputs`, with `--workspace .`. It checks every project that `west list` prints, the product repository included.
2. **After the build:** before the build record and `west spdx`, with `--build-dir` for the build folder. This run also checks every Zephyr module in `zephyr_modules.txt`, and `ZEPHYR_BASE`, `APPLICATION_SOURCE_DIR` and `APP_DIR` in `CMakeCache.txt`: each must lie in a checked project. It also sees files that the build wrote into a source tree. For a sysbuild build, give the top folder and each image folder, for example `--build-dir product-x/build/signed --build-dir product-x/build/signed/app --build-dir product-x/build/signed/mcuboot`.

Exit status `0` means every tree is clean. `1` means refused, with one `error:` line for each cause. `2` is a usage error, such as no `git`, no `west` or an `--allow-ignored` pattern that allows everything. Stop the release on any status other than `0`.

| Refusal | Meaning | What to do |
| --- | --- | --- |
| `tracked files modified, staged or deleted` | The checkout differs from its commit | Restore the file, or commit the change and tag again. Never release from the changed tree |
| `untracked files` | A file that Git does not track is in a project | Delete it, or commit it if the build needs it |
| `ignored files` | A file that `.gitignore` hides is in a project | Start again from a fresh workspace |
| `checked-out submodules` | A submodule folder holds files, and the check does not look inside it | Make the submodule a west project. A submodule that is not checked out, an empty folder as west leaves it, passes |
| `assume-unchanged or skip-worktree` | `git status` does not show changes to these files | Clear the marks with `git update-index --no-assume-unchanged` or `--no-skip-worktree` and run again |
| `missing`, `not a Git work tree`, `not the top of a Git work tree` or `no commit checked out` | A west project is not cloned, or a path is wrong. Git's own reason follows in brackets, such as dubious ownership in a container | Run `west update` in a fresh workspace, or fix what Git reports |
| `git status failed` or `git ls-files ... failed` | Git cannot read the repository | Start again from a fresh workspace |
| `the environment sets ZEPHYR_EXTRA_MODULES` (or `ZEPHYR_MODULES`, `EXTRA_ZEPHYR_MODULES`) | Zephyr adds modules that the west manifest does not pin | Unset the variable, and add the module to the manifest |
| `not in a checked project` or `inside a build folder` | A module or source folder of the build lies outside every west project, for example from `-DZEPHYR_EXTRA_MODULES`, or inside the build output | Add the module to the manifest as a west project and freeze again |
| `no CMakeCache.txt`, `no zephyr_modules.txt`, `holds a checked project` | The folder is not a Zephyr build folder | Give the build folder after CMake has run |

**Ignored files.** The check refuses every ignored file, except files inside a `--build-dir` folder and files whose path from the project root matches an `--allow-ignored` pattern. An ignored file can still enter a build, as a generated header or a local configuration file does, so a general exception would hide what the check looks for. The flow allows only `build/inputs.json`, which the build record writes; add a pattern only for a file that cannot reach the image, and record why in the release record.

**Python bytecode.** Bytecode in `__pycache__` refuses as an ignored or untracked file. The flow sets `PYTHONDONTWRITEBYTECODE=1`, which stops Python from writing `.pyc` files on import (`python3 -h`, option `-B`). Where a project ignores `__pycache__`, `--allow-ignored '__pycache__/*' --allow-ignored '*/__pycache__/*'` is the alternative.

**Binary blobs.** `west blobs fetch` stores blobs in a module's `zephyr/blobs/` folder (Zephyr "West extension commands", `west blobs`), outside Git, so they refuse as untracked or ignored files. If the module ignores that folder, allow it with `--allow-ignored 'zephyr/blobs/*'` and record the blobs and their SHA-256 in the release record. If they show as untracked, the check cannot pass, and the product decides how to deliver them before the release. The Crux template fetches no blobs.

**Submodules.** MCUboot at the revision that Crux pins declares eight submodules in `.gitmodules`, among them `ext/mbedtls-3.6.0` and `ext/mbedtls-4.1.0`. West does not check them out, so they are empty folders and pass. The pinned Mbed TLS, TF-PSA-Crypto and Zephyr revisions have no `.gitmodules`.

**Limits.**

- A pass shows that each checked tree equals its commit when the check runs. It does not prove that the build is reproducible ([Build path](#build-path)).
- It does not compare a project's commit with the manifest; `west crux-pins` and the build record do. The build record refuses a changed or untracked file in a dependency project, but only records the state of the product repository, and it does not look at ignored files or modules.
- It does not read the `dirty`, `extra` and `off` states in `zephyr.meta`. A module that `-DZEPHYR_EXTRA_MODULES` adds from inside a checked project passes, because that project's commit pins its files.
- Git settings in the global or system configuration can hide a difference: `core.fileMode=false`, common on WSL, hides mode changes, and `core.autocrlf` or a clean filter changes what Git compares. The check keeps these settings, because dropping the global configuration would also drop `safe.directory`, which a container build needs. Build with Git's default settings.
- Other build inputs, such as `-DEXTRA_CONF_FILE` or `-DDTC_OVERLAY_FILE` given from outside the workspace, are not checked.
- **Not verified:** a run on a real release workspace and build. A file that a real build writes into a source tree would refuse the second run.

## Signed release with sysbuild and MCUboot

A product that boots through MCUboot builds with sysbuild: one command builds MCUboot and the application as two images and signs the application. The template holds this build for the RT1060-EVKB in `templates/product/app/sysbuild.conf` and `templates/product/app/sysbuild/` ([Build a signed image](../templates/product/README.md#build-a-signed-image)). Sysbuild gives each image its own folder in the build directory, named after its source folder: `app` for the application, `mcuboot` for MCUboot.

Freeze, tag and prepare the fresh workspace as [Release flow](#release-flow) says. Then use these commands in place of its build, report and SBOM commands. Replace `<board>` with your board target and `<key>` with the absolute path of the product's signing key.

```sh
west build --sysbuild -b <board> -d product-x/build/signed product-x/app -- \
    -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \
    -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"<key>\"
west build -d product-x/build/signed/app -t rom_report
west build -d product-x/build/signed/app -t ram_report
west spdx -d product-x/build/signed/app
west spdx -d product-x/build/signed/app --spdx-version 3.0 -s product-x/build/signed/app/spdx3
python3 crux/scripts/check-spdx-output.py --spdx2 product-x/build/signed/app/spdx --spdx3 product-x/build/signed/app/spdx3
python3 bootloader/mcuboot/scripts/imgtool.py verify -k <key> product-x/build/signed/app/zephyr/zephyr.signed.bin
```

- **Signing key.** Without the key option, Zephyr signs with MCUboot's published development key, `root-ec-p256.pem` of the MCUboot checkout, and logs a warning. That key is public: never program or ship an image signed with it. A product signs each release with its own key, an ECDSA P-256 key that it generates and keeps outside every repository, and passes it as above. MCUboot embeds the public half of the same key file, so the key also decides which images the bootloader accepts (Zephyr v4.5.0 `share/sysbuild/images/bootloader/Kconfig`, `BOOT_SIGNATURE_KEY_FILE`). Crux holds no key and no key-generation step.
- **Zephyr gate.** Under sysbuild a `-D` option without an image prefix reaches the application image, where the Crux module runs its gate (Zephyr "Sysbuild", configuration namespacing). Crux reads the option there through `zephyr_get(... SYSBUILD LOCAL)`, which gives the unprefixed option to the application image only, so the MCUboot image only warns at the gate when its Zephyr is not the verified release.
- **Image folders.** Reports and `west spdx` take the image folder, as Zephyr's sysbuild guide says for the reports ("Dedicated image build targets"). `west spdx -d product-x/build/signed/app` covers the application image and not MCUboot. The template sets `CONFIG_BUILD_OUTPUT_META=y` in `templates/product/app/sysbuild/mcuboot.conf`, the Kconfig fragment that sysbuild adds to the MCUboot image, so the MCUboot image writes its build record `zephyr.meta`, which the MCUboot document needs ([MCUboot image](product-composition.md#mcuboot-image)). A product without that file passes `-Dmcuboot_CONFIG_BUILD_OUTPUT_META=y` on the build command instead.
- **Build record.** `scripts/record-build-provenance.py` does not take a sysbuild build yet. It reads the west workspace from `build_info.yml` in the folder that it is given, and `west build` writes that entry only into the top folder, `product-x/build/signed`, not into an image folder (Zephyr v4.5.0 `scripts/west_commands/build.py`). This is **Inference** from reading the source; no run tried it. Until the script reads a sysbuild build, a signed release has no build record.
- **Images.** The images follow the binaries rule of [Release bundle](#release-bundle), with its one exception for development images. Which image the release manifest's image hash names is not decided ([Identity](product-composition.md#identity)).

| Image | What it is |
| --- | --- |
| `product-x/build/signed/mcuboot/zephyr/zephyr.bin` | MCUboot, for the boot partition |
| `product-x/build/signed/app/zephyr/zephyr.signed.confirmed.bin` | The signed application, padded to the slot and marked confirmed, the form of first programming ([boot composition](boot-composition.md#what-the-build-produces)) |
| `product-x/build/signed/app/zephyr/zephyr.signed.bin` | The signed application, not confirmed. In RAM load with revert, MCUboot boots such an image once as a test and reverts it unless the application confirms it. The template application does not confirm itself |

**Not verified:** anything on a board, so whether MCUboot boots, loads and reverts these images; a build with a product key, because CI builds the template only with the development key; `imgtool verify` with a key file that holds only the public key. The template's signed build, its signature check and its application SBOM run in CI in the nightly board build of the template (`tests/framework/template/run.sh board`), not on every pull request.

## Build path

Build at the same absolute path when you compare two builds of one source. The evidence for this is limited, so the rule is only as strong as that.

- **ELF files differ.** In [Stage 8](evidence/boot-update/stage8-reproducibility-and-signing.md), builds with different build directories gave ELF files that differed only in `.debug_info`, `.debug_line` and `.debug_str`, which hold the path. The unsigned `zephyr.bin` of all four pairs was byte-identical. The signed images differed only in the signature. That trial varied the build directory only, in one container, on an older trial tree. It did not vary the source or workspace path, and no rebuild at one path was made to confirm the path as the sole cause. Nothing has compared two real builds of the current composition ([boot reproducibility](boot-reproducibility.md)).
- **What Zephyr strips.** Zephyr's `CONFIG_BUILD_OUTPUT_STRIP_PATHS` (on by default; Crux does not change it) passes `-fmacro-prefix-map` for the application source, `ZEPHYR_BASE` and the west top directory, so `__FILE__` does not carry them. Zephyr adds no `-fdebug-prefix-map` or `-ffile-prefix-map`, and the Crux presets and scripts add none, so debug sections keep the path. **Inference** from reading Zephyr 4.4.0 CMake: a path outside those three directories, in a macro or an assertion, could still reach the image. Not tested.
- **Compare an ELF or its map only from the same path.** Compare flashable images (`zephyr.bin`, `.hex`) from another path only as a check that was expected to pass, not as a guarantee: a difference there means rebuild at the first path before you suspect the source.
- **A prefix map is untested here.** On a host `clang` object file, `-fmacro-prefix-map` alone left the path in the debug info, and adding `-ffile-prefix-map` removed it, so the objects from two paths were identical. That is an illustration of the flags, not a Crux or Zephyr build. Whether the option would make a Crux ELF path-independent is **Not verified**, and it is not adopted.

## Release bundle

A bundle is a folder of text items and one `release-manifest.json` that lists the hash of each other item. It holds hashes and identities, never an image.

A provisional schema and checker for it exist in this repository: the manifest schema [`docs/schemas/release-manifest.schema.json`](schemas/release-manifest.schema.json) and the checker [`scripts/check-release-bundle.py`](../scripts/check-release-bundle.py). [Release bundle schema and checker](release-bundle-checker.md) describes them, what the checker refuses and what it cannot detect. They can still change before a product's first real release, and no product release has been made with them. There is no generic product assembler, so a product writes its own bundle. The framework's release has its own assembler for the base image ([framework release](framework/release.md)). The checker is the last step before an item leaves the repository, and it only reads.

| Item | Source | Audience |
| --- | --- | --- |
| Firmware image | `build/app/zephyr/zephyr.bin`, or the images of a [signed release](#signed-release-with-sysbuild-and-mcuboot) | Outward to customers through a private delivery channel only. In a public product repository, publish only its SHA-256, in the release manifest. Never attach the image, `.elf` or `.map` as a release asset or CI artefact; the one exception, for development images, is under **Policy** below |
| `licences/` | The licence texts of what the image contains | Outward |
| Outward SBOM | Reduced by the product from the SPDX 3.0 set of the full SBOM | Customers |
| `release-manifest.json` | Schema version, product version, release tag, toolchain (SDK) version, build image (container, runner or host), build target, hashes of the bundle's items, the SHA-256 of the image, the firmware identity and the name of its algorithm. Per vendor project, its delivery tag and the hash of its hash list. Each module replaced under a new name. The schema refuses any other top-level field, so a product's own fields, such as a security counter, and any other delivery the build record does not cover go in `extensions` | Internal |
| Build record | `build/app/provenance.json` | Internal |
| Lock file | `locks/west.frozen.yml` at the release tag | Internal |
| Pin report | Output of `west crux-pins` | Internal |
| Carried-changes list | For each fork and upstream branch, the history of local commits, `git log --no-merges <last-delivery-tag>..HEAD`, and what is actually carried, `git diff <last-delivery-tag> HEAD`. A fork names its upstream tag in place of the delivery tag | Internal |
| Full SBOM | `build/app/spdx/` (SPDX 2.3) and `build/app/spdx3/` (SPDX 3.0). A product that ships MCUboot adds `mcuboot-image.spdx` in a folder of its own ([MCUboot image](product-composition.md#mcuboot-image)) | Internal. Authorities receive it on request |
| Debug files | `build/app/zephyr/zephyr.elf` and `zephyr.map` | Internal only |

A public product repository publishes hashes only:

- **Policy.** This is the owner's binaries policy for product repositories: the firmware image, `.elf` and `.map` are never a release asset or a CI artefact, and customers receive the image through a private delivery channel. One exception (owner decision of 27 December 2026): development images may go to a private internal package feed ([Azure Artifacts](ci.md#azure-artifacts)), never to a public repository or to GitHub.
- **Checker.** For the bundle, the checker enforces hashes only by default, and it has no mode that allows an image. It refuses a bundle that holds a file with an image suffix such as `.bin`, `.elf` or `.map`, a file that starts like an ELF, or a file whose SHA-256 equals the manifest's image hash. So in a public product repository the firmware image and the debug files of the table are not bundle items, and the manifest holds the image's hash. A mode for a private product that keeps the image in its bundle does not exist. It would be added when such a product needs it, with its own review.
- **Scope.** The rule is not a Crux-wide rule. The GitHub Actions workflows of crux itself upload test and sample images built from public source (ELF, BIN and map files, kept 14 days) as provenance checks and board-test evidence, an exception the owner accepted. The `Jenkinsfile` archives only the check reports, logs and CI image record under `build/ci/` and the SBOMs that its checks write; it archives no image, `.elf` or `.map` file ([Archived files](ci.md#archived-files)). Its Publish stage uses the exception above, which also covers the starter image of `templates/product/`, although that image contains the framework.

The checker's no-image rules are structural, its path scan is a pattern and its private-string scan is a substring match, and the manifest is not signed, so the hashes show integrity and not origin. See [What is faked or heuristic](release-bundle-checker.md#what-is-faked-or-heuristic).

Repairing identity and adding prebuilt libraries applies from the first release, also for the internal set. See [SBOM](product-composition.md#sbom). The reduction tool waits until an SBOM first goes outward.
