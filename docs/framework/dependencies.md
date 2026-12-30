# Dependencies

**Reader:** anyone who changes what the framework's CI fetches or checks a licence. **Summary:** the framework is part of the Crux repository and has no west manifest of its own. Its CI workspace uses [`scripts/ci/west-framework.yml`](../../scripts/ci/west-framework.yml), which imports Crux's own `west.yml` without the wolf projects and keeps picolibc on. This page says what each project is, why it is there and under which licence its project states it is distributed. It is a reading aid, not a licence review: the licence text in each project and the SPDX files of the release dry run are the record.

## Workspace manifest

`scripts/ci/west-framework.yml` imports Crux's own `west.yml` (`self: import`), so every project comes at the revision that Crux pins, with two changes:

- `name-blocklist: [wolfssl, wolfssh, wolfpsa, picolibc]` drops the GPL and commercial stacks of the optional group `crux-secure-management`, and picolibc, from the import.
- picolibc is listed again without a group, at Crux's revision, so it is always active in the framework's workspace. The `native_sim` scenarios of `tests/framework` need it.

```mermaid
flowchart TD
    WF["scripts/ci/west-framework.yml<br/>the framework's CI workspace"]
    CW["west.yml of Crux<br/>imported, wolf projects blocked"]
    ZP["zephyr v4.5.0"]
    MOD["cmsis, cmsis_6, hal_nxp, littlefs, fatfs<br/>Zephyr modules that Crux lets through"]
    PL["picolibc<br/>always on, native_sim tests"]
    OFF["crux-secure-management, crux-reliance, crux-boot, crux-rtt, crux-serial-recovery<br/>groups, off"]
    WF --> CW
    WF --> PL
    CW --> ZP
    ZP --> MOD
    CW -. "group filter keeps off" .-> OFF
```

A product that uses the framework imports Crux the same way: [`templates/product/west.yml`](../../templates/product/west.yml), the manifest of the application template, blocks the three wolf projects and switches on `crux-secure-management`, `crux-framework-test` and `crux-boot` (MCUboot, for the signed build).

## Projects

| Project | Revision | Route | Why it is here | Licence as the project states it |
|---|---|---|---|---|
| `zephyr` | `41d10b59730406bbab4ca9f1fbbe9e96aafb4966` (v4.5.0) | Crux's `west.yml` | The RTOS the image is built on | Apache-2.0 |
| `cmsis` | `512cc7e895e8491696b61f7ba8066b4a182569b8` | Zephyr's manifest, through Crux's allow-list | Arm Cortex-M core headers that Zephyr's Cortex-M support uses | Apache-2.0 |
| `cmsis_6` | `1c1840af7a7e757d6e2fec3ddb0e5ce0dfcc93c8` | Zephyr's manifest, through Crux's allow-list | Arm core headers of the newer CMSIS interface, which Zephyr's manifest also names | Apache-2.0 |
| `hal_nxp` | `a8b437ef366ff9a6f9bee3377dc189c4d2623f5b` | Zephyr's manifest, through Crux's allow-list | Drivers for the NXP RT1060 and its peripherals | BSD-3-Clause (its content register names `LICENSE.BSD-3`) |
| `littlefs` | `e9a8638fc228e43a3156ed3ac602229af3e3c1d5` | Zephyr's manifest, through Crux's allow-list | A file system module that Zephyr's manifest names and that the Crux allow-list lets through | BSD-3-Clause |
| `fatfs` | `4f60a12c58c3de4246857ad87c40239ecd93349b` | Zephyr's manifest, through Crux's allow-list | The FAT file system of the base image's storage, on a RAM disk on the RT1060-EVKB | A permissive source licence of its own (FatFs, ChaN), stated in the header of `ff.c` |
| `picolibc` | `01254932e8e81085817ed61fd858648584ffe37c` | `west-framework.yml`, at Crux's revision (Crux's group `crux-framework-test`) | An embedded C library for the `native_sim` scenarios of `tests/framework`: the Crux web adapter refuses the native C library of `native_sim`. Target builds use the toolchain's Picolibc, not this project | Mixed: its `COPYING.picolibc` lists BSD-3-Clause for the project and other terms for some files. Read that file for the exact set |
| `mbedtls` | `c43f34b93797e81fd0257c30004dcd0ae332ae51` (Mbed TLS 4.1.1) | Crux's `west.yml`, group `crux-secure-management` | TLS for the base image's HTTPS management; fetched only by the jobs that build the base image | Apache-2.0 or GPL-2.0-or-later, at the user's choice, as its `LICENSE` states |
| `tf-psa-crypto` | `765af96a20a2b408474dcd950372ba9af4d26b62` (TF-PSA-Crypto 1.1.1) | Crux's `west.yml`, group `crux-secure-management` | The PSA Crypto implementation that Mbed TLS 4 uses; fetched with `mbedtls` | Apache-2.0 or GPL-2.0-or-later, at the user's choice, as its `LICENSE` states |
| `mcuboot` | `d7a6b3d9f4e3c3781c27bf7b6c401fff9c6d4b46` (2.5.2, from Zephyr's `v4.5-branch`) | Crux's `west.yml`, group `crux-boot`, off | The bootutil library of an image with `CONFIG_CRUX_FRAMEWORK_UPDATE`. In the framework's own workspace, only the two update image checks fetch it | Apache-2.0 |
| `zcbor` | `9164bd18dcd88ff9d9ef98279501fc1093571017` | Crux's `west.yml`, group `crux-serial-recovery`, off | MCUboot's serial recovery, [for development builds only](../boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session) until this pin moves. No image of the framework uses it | Apache-2.0 |
| `segger` | `50892fdbcf2f570e67baa72b8894a66b16946f72` | Crux's `west.yml`, group `crux-rtt`, off | Not used by the framework | A BSD-style licence stated in the source file headers |
| `reliance-edge` | `6706984258c5bb61c778fe8ca2edd04b559efb78` (v3.0) | Crux's `west.yml`, group `crux-reliance`, off | The volume of an image that selects `CONFIG_CRUX_FILE_RELIANCE_EDGE`. No image of the framework's own jobs does; two test images outside them link it ([test suites](../../tests/suites.md#emmc-simulator-on-native_sim)) | GPLv2 for the open-source edition |

Every revision is Crux's: change it in Crux's `west.yml` under Crux's rules, and this table with it. picolibc's entry in `west-framework.yml` must stay equal to Crux's; `west crux-pins` reports a difference as `MISMATCH`, and `tests/framework/tooling/test_ci_tiers.py` compares the two entries.

## Disabled groups

The Crux manifest defines six optional groups and filters all of them out. The framework's workspace keeps them off; only picolibc of `crux-framework-test` is on, through its own entry.

| Group | What it would fetch | Why it stays off |
|---|---|---|
| `crux-secure-management` | With the blocklist, the Mbed TLS modules only. In the Crux manifest the group also holds wolfSSL, wolfSSH and wolfPSA, which are available under GPL or commercial terms | The wolf projects are not under the Apache-2.0 terms of this repository and stay out by the name blocklist. The base image needs the Mbed TLS modules, so the jobs that build it switch the group on in their own runner, after `scripts/framework/check_mbed_only.py` has checked the resolved project list |
| `crux-reliance` | The Reliance Edge file system | Source under GPLv2, left off by the same decision. An image that links it is a test image: it is not distributed, and CI does not upload it |
| `crux-boot` | MCUboot (`mcuboot`), Apache-2.0 | No default image needs it. `scripts/framework/check-update-image.sh` switches it on for the images with the [update commands](capabilities.md#update-commands) and switches it off again |
| `crux-serial-recovery` | `zcbor`, Apache-2.0 | Only an MCUboot with serial recovery needs it, [for development builds only](../boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session); no image of the framework has one |
| `crux-rtt` | The SEGGER RTT sources (`segger`) | Crux uses RTT for development images only and refuses it in any image without `CONFIG_CRUX_DEVELOPMENT_IMAGE`; no image of the framework uses RTT |
| `crux-framework-test` | picolibc | Off for every Core-only workspace; the framework's workspace lists picolibc itself |

The Crux manifest puts the Mbed TLS modules (`mbedtls`, `tf-psa-crypto`) in `crux-secure-management`, the same group as the GPL stacks (`wolfssl`, `wolfssh`, `wolfpsa`), so enabling the group alone would activate all five. The workspace manifest therefore imports Crux with a `name-blocklist`, and West drops those three projects from the resolved manifest; `west config manifest.group-filter -- +crux-secure-management` then activates the Mbed pair and nothing else (`crux-reliance` stays off).

`scripts/framework/check_mbed_only.py` reads `west list --all -f '{name} {active}'` and fails if a wolf project is listed at all, if Reliance Edge is active, if the Mbed pair is active in the default workspace, or if it is not active with the group on. In the group-on state it also compares with the default listing: the projects that become active must be exactly the Mbed pair, so a project that the group would activate beyond the Mbed pair fails the check. The `West pins` job runs it in both states and runs a negative control (the import without the blocklist, group on) that must fail.

The proof is at the project-list level, and the jobs named below add the fetch. The jobs that build an image, and `West pins`, run `west update` with the group off. The `base build` job and the `Budget` row of `base`, the `Dev container` job, the rebuild comparison and the release dry run switch the group on in their own runner, only after this check has passed, then run `west update` and assert that no wolf project is in the workspace. The product integration check (`tests/framework/product_integration/run.sh`, every night) and the application template checks (`tests/framework/template/run.sh workspace`, in the `application template` job of the full tier, which a documentation-only change skips while it is developed ([selection rules](../ci.md#selection-rules)), and, before the nightly board build of the copy, in the `base build` job) do the same in their own workspace. A fetch with the group on is not run anywhere else. That enabling the group clones only the Mbed pair rests on west cloning only active projects; the CI run of the former `management` configuration, read from its job logs, records the first fetch with the group on, at `bb3ffefd`.

A blocklist is used and not an allowlist because an allowlist drops Zephyr and everything it imports if `zephyr` is left out of it; the cost is that it names what is known today, so when Crux adds a project to the group, the delta check fails and the blocklist must follow.

## Include check

For the product include check, the `Boundary check` job runs Crux's `templates/product/check_domain_includes.py` and its wrapper `templates/product/style/check-includes.sh` on the framework's files. `scripts/framework/check_include_domains.py` runs the same check locally:

```sh
python3 scripts/framework/check_include_domains.py
```

It runs the checker (`--product .`), then the wrapper, of this tree over a copy of the framework's tracked files only. A missing file stops it before anything runs (exit 2); a violation fails it. Both files are files of this repository, so nothing is downloaded or pinned: a change of either file is checked with the change. `--checker FILE` or `--wrapper FILE` runs one file only, as the two CI checks do.
