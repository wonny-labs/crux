# Update agent work package: Host and native_sim results against #297

For reviewers of [#297](https://github.com/wonny-labs/crux/issues/297) (milestone M9) and of the work package U8 of the [update agent design proposal](../../plans/update-agent-design-proposal.md#u8-proposed-work-package). It records which #297 criteria the software results meet and which they do not. **Conclusion: no #297 criterion is met.** Host and `native_sim` results cover the software part of the image state conformance cases and the update path; every criterion that needs target evidence, a board or a power fixture has no result.

| Field | Value |
| --- | --- |
| Work | Work package U8 of #297: pull requests [#620](https://github.com/wonny-labs/crux/pull/620) (contract and agent core), [#632](https://github.com/wonny-labs/crux/pull/632) (Zephyr providers and `native_sim` suite) and [#663](https://github.com/wonny-labs/crux/pull/663) (case V2, header-privacy check, this record). Follow-up issue [#661](https://github.com/wonny-labs/crux/issues/661). |
| Revision | `d0ac76ba583a485c3c5782ac79c10b56d7f7ecca` (branch `feat/update-agent-package-criteria`), merged with `main` `838f0b14` in the CI merge ref |
| CI run | [46774790396](https://github.com/wonny-labs/crux/actions/runs/46774790396), full tier: 39 of 39 jobs passed, the gate included; the merge ref was `5eb8c0d9` |
| Evidence class | **Host test, `native_sim` run and `native_sim` build only.** No board target was built for these components, no image was programmed or booted, and no bootloader binary, power fixture or eMMC device took part. |
| Labels | **Verified by CI**: the check passed in the run above. **Verified locally**: run by the author on macOS arm64 with Apple clang. **Not verified**: not checked, or needs a board. |
| Approvals | The U8 scope (owner, 28 November 2026, [Owner decisions](../../plans/update-agent-design-proposal.md#owner-decisions)). The items of this record, item 2a of the owner's answer of 2 December 2026, quoted in #663. |

## 1. Inputs and pins

| Item | Value |
| --- | --- |
| Zephyr | `41d10b59730406bbab4ca9f1fbbe9e96aafb4966` (v4.5.0), as `west.yml` pins |
| MCUboot | `725d63c9d5bc1bb572d802e7a768daf504186daf` (`crux-boot` west group) |
| TF-PSA-Crypto | `765af96a20a2b408474dcd950372ba9af4d26b62` |
| Platform | `native_sim/native/64`, host toolchain of the CI image |

## 2. Results

| Check (CI id) | What it runs | Result |
| --- | --- | --- |
| `host-offline` and the other Host checks | `tests/image_state` (`ImageState.pure`, `.provider`, `.scenarios`, `.nodiscard`, `.boundary`) and `tests/update_agent` (`UpdateAgent.gates`, `.table`, `.power_cut`, `.encoding`, `.nodiscard`, `.boundary`) in the Host CTest set | **Verified by CI**: 340 of 340 Host tests passed in job `host`, these 11 included |
| `update-agent-native-sim` | `tests/update_agent/zephyr`: request then confirm, request then revert, refusals, case V2, the NVS record cut at every byte, power cuts across an attempt | **Verified by CI**: 6 of 6 cases passed, 0 failed, 0 skipped |
| `update-agent-header-privacy` | `tests/update_agent/zephyr_headers`, build only: one probe per Zephyr target (`crux::image_state`, `crux_image_state_zephyr`, `crux::update_agent`, `crux_update_agent_zephyr`) with only that target's usage requirements, and `image_state_blinfo.c` | **Verified by CI**: the configuration built; 4 probes and `image_state_blinfo.c` compiled |

The header-privacy check failed at `e9d63093` ([run 46771577938](https://github.com/wonny-labs/crux/actions/runs/46771577938)) with `#error "image_state_port.h is reachable"` and `#error "update_agent_port.h is reachable"`: both provider libraries exported their private directories. It passes after `d0ac76ba` made them `PRIVATE`. Case V2 passed in both runs; it checks behaviour that already existed. **Verified locally:** with the model's comparison changed to honour the build number, the assertions of V2 fail for 3 of the 15 vectors.

## 3. #297 criteria

| #297 criterion | Host | `native_sim` | Board or fixture |
| --- | --- | --- | --- |
| Image-state conformance cases pass on Linux Host and Zephyr | S1 to S12, B1 to B4, R1 to R8, C1 to C3, V1, O1 to O8 | N1 and V2 only; the `native_sim` column of the other cases is not run | Not applicable |
| Target evidence: test and confirm, return to a bootable confirmed image, rejection of an older image, declared recovery cases | Over the Host hand model only (`UpdateAgent.power_cut`, `ImageState.scenarios`) | Over the hand model and the real bootutil (`update-agent-native-sim`) | **None** |
| Target evidence of the declared power-interruption cases | Every cut point of the U5 table over the hand model | Sampled cut points of a whole attempt | **None** (needs a power fixture and its own approval) |
| Boot-result record derived at start from the shared boot data and slot state, stock shared data verified | Derivation over the Host double | Derivation with boot data supplied by the test; the `blinfo_lookup()` reader only compiled | **None**: what the stock shared data carries on the board is not verified (case T4) |
| Bootloader update and recovery level declared, bootloader version carried in the record | Version field carried and tested (B3) | Same, with a supplied version | **None** (case T5) |
| Anti-rollback and root-of-trust levels declared | The agent's strictly-newer check (software only) | Same, over PSA Crypto | **None**: no hardware-backed protection is verified |

## 4. Work package criteria (U8)

| U8 criterion | State |
| --- | --- |
| 1. Conformance cases on Host, and every case marked `native_sim` (including N1 and V2) on `native_sim` | Met on Host. Not met on `native_sim`: only N1 and V2 run; the `native_sim` column of S1 to S12, B1 to B4, R1 to R8, C1 to C3, V1 and O8 is not run |
| 2. Transition table and every U5 cut point | Met on Host; on `native_sim` at sampled cut points |
| 3. Version policy and refusals before the first write | Met on Host and `native_sim` |
| 4. A source that changes between the two reads is caught | Met on Host |
| 5. Record store contract with a cut at every operation | Met for the NVS provider on `native_sim` |
| 6. Public headers pass the checks and include no Zephyr, MCUboot or bootutil header | Met. Host boundary checks and the header-privacy check cover the include rule. The Doxygen part is met: every type and function declaration in `crux/image_state.h` and `crux/update_agent.h` carries a Doxygen-compatible `/** */` comment (read, not checked by a tool) |
| 7. This record | This file |
| 8. No hardware claim | No claim is made |

## 5. Not covered

- Any board target: the providers are built for `native_sim` only.
- The real bootloader: the hand model is not MCUboot's loader and does not validate images.
- The record partition on a board (row W3): only the `native_sim` overlays have it (#661).
- Known-answer vectors for the PSA verification, an `imgtool`-signed image, and NVS garbage collection under a cut.
- Bootutil headers in the application itself: the header-privacy check covers only what the Crux targets export (see the build checks of the [image state contract](../../image-state-contract.md#what-is-verified-and-by-what)).
