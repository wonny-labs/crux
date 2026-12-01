# Dependencies

The west manifest `west.yml` is the one place that names what this repository fetches. This page says
what each project is, why it is there and under which licence its project states it is distributed.
It is a reading aid, not a licence review: the licence text in each project and the SPDX files of the
release dry run are the record.

## Routes

| Route | Meaning | Check |
|---|---|---|
| Pinned via the Crux contract | The project is named in the Crux manifest at the pinned Crux revision, or in the Zephyr manifest that Crux pins. The revision is the one Crux states. | `west crux-pins` prints `CONTRACT` for `crux` and `OK` for each of these; a revision that differs without a stated reason prints `MISMATCH` and fails CI. |
| Product-only | The project is named in this repository's `west.yml` and in no Crux manifest. | Its pin is a comment-explained revision in `west.yml`. |
| The platform itself | `crux`, the project under evaluation. Its commit is chosen by this repository and imported with its manifest. | `west crux-pins` prints `CONTRACT crux` for it. |

```mermaid
flowchart TD
    CC["crux-controller<br/>west.yml, the manifest repository"]
    CP["crux<br/>pinned commit bf9a0bb1"]
    ZP["zephyr v4.5.0<br/>pinned by Crux"]
    MOD["cmsis, cmsis_6, hal_nxp, littlefs, fatfs<br/>Zephyr modules Crux lets through"]
    PL["picolibc<br/>product-only, native_sim test"]
    OFF["crux-secure-management, crux-reliance, crux-boot, crux-rtt<br/>groups, off"]
    CC --> CP
    CC --> PL
    CP --> ZP
    ZP --> MOD
    CP -. "group filter keeps off" .-> OFF
```

## Projects

| Project | Revision | Route | Why it is here | Licence as the project states it |
|---|---|---|---|---|
| `crux` | `bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d` (a commit, no Crux tag exists) | The platform itself: pinned in `west.yml`, its manifest is imported | The Crux components, the composition interfaces (`<crux/file_zephyr.h>` and the others of `framework/compose`) and the public management headers, which the base image uses in `framework/compose/management_start.c`. At this pin the Mbed TLS modules of the optional group follow the revisions in Zephyr's own manifest at v4.5.0 (Mbed TLS 4.1.1 and TF-PSA-Crypto 1.1.1), which the jobs that build the base image and the nightly `product-integration` and `template` jobs fetch, each in its own runner or workspace | Apache-2.0 |
| `zephyr` | `41d10b59730406bbab4ca9f1fbbe9e96aafb4966` (v4.5.0) | Pinned via the Crux contract | The RTOS the image is built on | Apache-2.0 |
| `cmsis` | `512cc7e895e8491696b61f7ba8066b4a182569b8` | Pinned via the Crux contract | Arm Cortex-M core headers that Zephyr's Cortex-M support uses | Apache-2.0 |
| `cmsis_6` | `1c1840af7a7e757d6e2fec3ddb0e5ce0dfcc93c8` | Pinned via the Crux contract | Arm core headers of the newer CMSIS interface, which Zephyr's manifest also names | Apache-2.0 |
| `hal_nxp` | `a8b437ef366ff9a6f9bee3377dc189c4d2623f5b` | Pinned via the Crux contract | Drivers for the NXP RT1060 and its peripherals | BSD-3-Clause (its content register names `LICENSE.BSD-3`) |
| `littlefs` | `e9a8638fc228e43a3156ed3ac602229af3e3c1d5` | Pinned via the Crux contract | A file system module that Zephyr's manifest names and that the Crux allow-list lets through | BSD-3-Clause |
| `fatfs` | `4f60a12c58c3de4246857ad87c40239ecd93349b` | Pinned via the Crux contract | The FAT file system of the base image's storage, on a RAM disk on the RT1060-EVKB | A permissive source licence of its own (FatFs, ChaN), stated in the header of `ff.c` |
| `picolibc` | `01254932e8e81085817ed61fd858648584ffe37c` | Product-only | An embedded C library for the `native_sim` scenarios of `tests/framework`: the Crux web adapter refuses the native C library of `native_sim`, and the Crux manifest does not import this module. Target builds use the toolchain's Picolibc, not this project. | Mixed: its `COPYING.picolibc` lists BSD-3-Clause for the project and other terms for some files. Read that file for the exact set. |

The revision of `picolibc` is the one in Zephyr's own manifest at the pinned Zephyr release, which is
why `west crux-pins` reports it as `OK`.

## Groups that stay off

The Crux manifest defines four optional groups and filters all of them out. This repository keeps them off in
`west.yml`, and CI would show a change in `west crux-pins` and in the lock.

| Group | What it would fetch | Why it stays off |
|---|---|---|
| `crux-secure-management` | With the narrowed import below, the Mbed TLS modules only. In the Crux manifest the group also holds wolfSSL, wolfSSH and wolfPSA, which are available under GPL or commercial terms | Off in `west.yml`, because the wolf projects are not under the Apache-2.0 terms of this repository and stay out by the name blocklist. The base image needs the Mbed TLS modules, so the jobs that build it switch the group on in their own runner, after `scripts/framework/check_mbed_only.py` has checked the resolved project list |
| `crux-reliance` | The Reliance Edge file system | Source under GPLv2, left off by the same decision |
| `crux-boot` | MCUboot (`mcuboot`), Apache-2.0 | Crux filters it out only to keep an ordinary workspace's fetch small; this repository has no boot capability and does not enable it |
| `crux-rtt` | The SEGGER RTT sources (`segger`), at the revision of Zephyr's own manifest, under a BSD-style licence stated in the source file headers | Crux uses RTT for development images only and refuses it in any image without `CONFIG_CRUX_DEVELOPMENT_IMAGE`; no image of this repository uses RTT, so the group stays off |

The Crux manifest puts the Mbed TLS modules (`mbedtls`, `tf-psa-crypto`) in `crux-secure-management`, the
same group as the GPL stacks (`wolfssl`, `wolfssh`, `wolfpsa`), so enabling the group alone would activate
all five. `west.yml` therefore imports Crux with `name-blocklist: [wolfssl, wolfssh, wolfpsa]`. West drops
those three projects from the resolved manifest, and `west config manifest.group-filter --
+crux-secure-management` would then activate the Mbed pair and nothing else (`crux-reliance` stays off). The
default jobs do not enable the group. The static check of `scripts/framework/check_mbed_only.py`, which the tooling tests run on `west.yml`, fails when `west.yml` switches on any of the four groups. The script reads `west list --all -f '{name}
{active}'` and fails if a wolf project is listed at all, if Reliance Edge is active, if the Mbed pair is
active in the default workspace, or if it is not active with the group on. In the group-on state it also
compares with the default listing: the projects that become active must be exactly the Mbed pair, so a
project that the group would activate beyond the Mbed pair fails the check. The `West pins` job runs it in
both states and runs a negative control (the import without the blocklist, group on) that must fail.

The proof is at the project-list level, and the jobs named below add the fetch.
The jobs that build an image, and `West pins`, run `west update` on the default workspace with the group off.
The `Boundary check` job fetches only `crux`, and `Patch style` fetches `crux` and the one Zephyr commit that it names, with a plain `west update` as its fallback.
The `base build` job and the `Budget` row of `base`, the `Dev container` job, the rebuild comparison, the release dry run and the `base build against Crux main` job switch the group on in their own runner or workspace, only after this check has passed on the project list, and then run `west update` and assert that no wolf project is in the workspace.
All but the `Budget` row also assert that both Mbed modules are on disk; the `Budget` row checks, through `check_mbed_only.py --mode mbed`, that the modules are active in the project list. The fresh workspace of the release dry run, made from the frozen manifest, checks its project list again with `--mode mbed`.
That enabling the group would clone only the Mbed pair rests on west cloning only active projects; `docs/framework/findings/s6-https-management.md` records the first fetch with the group on, at `bb3ffefd`.
The nightly product integration and application template checks switch it on in their own workspace after the same check of the project list (`tests/framework/product_integration/run.sh`, `tests/framework/template/run.sh`).
A fetch with the group on is not run anywhere else.
A blocklist is used and not an allowlist because an allowlist drops Zephyr and everything it imports if `zephyr` is left out of it, while a blocklist leaves the rest of the import alone; the cost is that it names what is known today, so when a pin moves, read the groups of the new Crux manifest, which the delta check also helps to catch.

## Changing a pin

A pin changes in its own pull request, with a reason in the commit message. A project that Crux pins
follows Crux: move the `crux` revision, then run `west crux-pins`. A product-only project needs a
comment in `west.yml` that says why it is there and where its revision comes from. The scheduled build
against Crux `main` (`.github/workflows/scheduled-main.yml`) shows ahead of time when a Crux pin
moves.

## Include check from a local Crux checkout

For the product include check, the `Boundary check` job of `ci.yml` downloads
`templates/product/check_domain_includes.py` and its wrapper `templates/product/style/check-includes.sh`
from a pinned Crux commit, checks their SHA-256 and runs them on this repository. `scripts/framework/check_include_domains.py` runs the same check
without a download, from the Crux checkout of the west workspace:

```sh
python3 scripts/framework/check_include_domains.py                  # Crux in ../crux
python3 scripts/framework/check_include_domains.py --crux-root DIR  # Crux somewhere else
```

It checks both files against the pinned hashes, then runs the checker (`--product .`) and the wrapper
from the repository root, as the workflow does. A missing file or another hash stops it before
anything runs (exit 2); a violation fails it. The pins come from `ci.yml` while that file exists; a
checkout without `.github/` reads them from `scripts/framework/include-check-pins.json`, which
`tests/framework/tooling/test_check_include_domains.py` keeps equal to `ci.yml`. A repin changes both files
together. The tooling tests also run the script when a Crux checkout sits beside the repository.
