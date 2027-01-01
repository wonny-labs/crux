# Test suites

This page is the reference for the test suites of Crux: for each area, the script that runs its tests, what the tests check and the document that states its results. How to run the checks before a pull request, and one test at a time, is in the [test guide](README.md).

| Test purpose | Runner or harness | Environment |
| --- | --- | --- |
| Portable components and periodic scenario logic | CTest with GoogleTest suites and standalone C/C++ tests | Linux Host |
| Zephyr components and integration | Twister with Ztest, console or the default harness | Zephyr `native_sim` |
| Basic periodic scenarios | Python runner through `scripts/test-time-periodic.sh` | Zephyr `native_sim` |
| Build tools and validation oracles | Python `unittest` | Linux host |
| Physical Time/RTC functional tests | Standalone pytest through `scripts/test-target.sh` | macOS, EVKB and J-Link |
| Physical device, network and integrated watchdog tests | Dedicated Python CLI capture runners | EVKB and a controlled peer setup on macOS |
| Out-of-tree consumer, all software levels | Python `unittest`; its Zephyr levels are opt-in | Linux host and Zephyr `native_sim` |
| Device-control tool | Python `unittest` with fake transports | Linux and macOS hosts |
| Power-cut wrapper `scripts/power_cut.py` | Python `unittest` with fake commands (`python3 -m unittest discover -s tests/power_cut -v`); no hub, probe or board | Linux host |

## Host: `time/` and `time_periodic_core/`

GoogleTest/CTest exercises the C17 Time implementation, calendar conversion and the portable command handler against the controlled host backend. The C++ tests include the public C headers and call the C17 implementation; the build does not recompile production `.c` sources as C++. The periodic core Host tests cover portable scheduling, readiness, freshness, recovery and joint owner-health logic. CTest applies a 30-second limit to each Time host test.

`BUILD_TESTING` sets the initial default of `CRUX_BUILD_TESTS`, which controls Crux's internal tests and the GoogleTest/C++ setup. In an existing build directory, set `CRUX_BUILD_TESTS=OFF` explicitly to disable them. A library-only build also sets `CRUX_BUILD_HOST_SAMPLE=OFF` and `CRUX_BUILD_TIME_PERIODIC_SCENARIO=OFF`. See the [build guide](../docs/build.md#linux-host-build).

## Zephyr: `time/zephyr/`

Twister builds and runs the C17 Ztest application on three `native_sim/native/64` configurations: RTC emulator, absent RTC and a controlled fake RTC driver. The tests cover system realtime, authority and snapshot consistency, ISR rejection, explicit RTC storage, failure isolation, the shared command handler and the Zephyr Shell adapter on the dummy Shell backend. Host tests own portable behaviour; Ztest covers native integration and the Shell boundary.

```sh
scripts/test-zephyr-time.sh 'mimxrt1060_evk@B//qspi'
```

This runs the `native_sim` Ztests, builds the clock shell sample (`samples/time/shell`) for simulation, cross-builds its EVKB image and cross-builds `samples/hello_crux/zephyr` for the same board.

## Build tools: `build/`

Python `unittest` checks the build and validation tooling. Run it on Linux; host CI runs it too:

```sh
python3 -m unittest discover -s tests/build -v
```

Install `west` and `pyyaml` (the host CI job pins `west==1.5.0` and `pyyaml==6.0.3`) and set `CLANG_TIDY` to a clang-tidy 18 binary, or the manifest, workspace and real-tool cases skip. A skipped case passes, so a run without them says less. Two product style cases skip even in CI, because they need a Zephyr tree (`ZEPHYR_BASE`). `tests/build/test_ci_wiring.py` fails if the sanitizer preset stops aborting on undefined behaviour, or if a workflow stops running the File service checks, the Zephyr smoke check, those installs or the `CLANG_TIDY` setting.

Each tool has a `tests/build/test_<tool>.py` that runs on throwaway repositories, synthetic images or fixture files and needs no network, key, board or west workspace unless the file says so:

| Tool | Where it is described |
| --- | --- |
| Crux pin bot scripts | [Keeping the Crux pin current](../docs/product-dependencies.md#keeping-the-crux-pin-current) |
| `scripts/gen-compat-table.py` | [Compatibility table](../docs/compatibility-table.md) |
| `scripts/check-release-bundle.py` | [Release bundle checker](../docs/release-bundle-checker.md) |
| `scripts/check-spdx-output.py` | [SBOM](../docs/product-composition.md#sbom) |
| `scripts/check-release-clean-tree.py` | [Clean-tree check](../docs/product-release.md#clean-tree-check) |
| `tests/target/inspect_boot_image.py` | [Boot image inspection](../docs/boot-image-inspection.md) |
| `tests/target/check_hab_structure.py` | [HAB status](../docs/boot-hab-status.md) |
| `zephyr/boot/hab_sign_image.py` | [HAB signing of MCUboot offline](../docs/boot-hab-signing.md) |
| `zephyr/boot/hab_verify_image.py` | [HAB signing of MCUboot offline, step 5](../docs/boot-hab-signing.md#5-verify-the-signature-independently) |
| `zephyr/boot/hab_fuse_record.py` | [HAB signing of MCUboot offline, step 6](../docs/boot-hab-signing.md#6-write-the-fuse-record-and-verify-against-it) |
| `tests/target/compare_boot_builds.py`, `check_boot_reproducibility.sh` | [Boot reproducibility](../docs/boot-reproducibility.md) |
| `scripts/check-boot-config.py` | [Boot composition](../docs/boot-composition.md) |
| `zephyr/patches.yml`, the patch of MCUboot (`test_mcuboot_ram_load_patch.py`; the runs of MCUboot need its checkout and skip without it, as in the CI job of these tests) | [Patches applied with `west patch`](../zephyr/patches/README.md) |
| `zephyr/boot/hooks/boot_go.c`, the restart without an image, and uploads in serial recovery that are cut, damaged or wrongly signed (`test_boot_go_hook.py`; its runs of MCUboot need the checkout as above) | [Without an image that starts](../docs/boot-emmc-backend-prototype.md#without-an-image-that-starts) |
| `zephyr/boot/hooks/boot_watchdog.c`, the watchdog that MCUboot starts (`test_boot_watchdog_hook.py`; its runs need MCUboot, Zephyr and hal_nxp in the workspace and skip without one of them) | [Watchdog from MCUboot on](../docs/boot-emmc-backend-prototype.md#watchdog-from-mcuboot-on) |
| Hand-over of a running watchdog to Crux System (`test_watchdog_hand_over.py`; its runs over the registers need Zephyr and hal_nxp in the workspace and skip without them, except in `scripts/test-system.sh`) | [Watchdog lifecycle and ownership](../docs/system-contract.md#watchdog-lifecycle-and-ownership) |
| `scripts/check-secure-boot-settings.py`, `scripts/check-hab-signing.py` | [Secure boot settings and HAB signing checks](#secure-boot-settings-and-hab-signing-checks) |
| `tests/target/compare-mcuboot-crypto-backends.sh` | [Comparison record](../docs/plans/mcuboot-crypto-backend-comparison.md) |

`tests/build/test_hab_signing.py` signs a synthetic image with throwaway HAB keys that it creates in a temporary directory and deletes, using a pinned SPSDK (`tests/target/hab-requirements.txt` and `hab-constraints.txt`), and runs the structure checker on the result. It is skipped when SPSDK is not installed, and the `hab-signing` workflow installs it and requires it. It needs no board, fuse or stored key and verifies no signature. See the [HAB status page](../docs/boot-hab-status.md).

`tests/build/test_hab_sign_image.py` tests the offline signing step. Its CSF, header and path tests, and its sign tests with stand-ins for the SPSDK commands, use synthetic images and the standard library, so the `build-tests` check runs them. The signing tests are in `tests/build/hab_sign_image_spsdk/test_hab_signing.py` and need the pinned SPSDK on PATH: they create throwaway RSA-3072 and RSA-2048 key sets in a temporary directory, sign synthetic NOR and eMMC images laid out as the repository's MCUboot builds (the eMMC one as `tests/build/test_emmc_boot_image.py` builds it) and delete everything. They are skipped without SPSDK unless `CRUX_REQUIRE_SPSDK=1`. The file has the name `test_hab_signing.py` because the `hab-signing` job selects that name anywhere under `tests/build` and installs SPSDK and sets `CRUX_REQUIRE_SPSDK=1` for it. Do not rename it.

`tests/build/test_hab_verify_image.py` tests the independent signature check on synthetic CSFs with the standard library. It covers refusals that come before a signature check, among them: no CSF, an unreadable or unknown CSF command, the command order, a wrong format, flag, key slot or block presence in each of the five commands, an IMG key installed from a slot other than the SRK or into a slot outside 2 to 5, an Install SRK index beyond the SRK table or other than the expected one, every Unlock command without `--unlock-srk-revocation`, and with it a missing, second, misplaced or other Unlock than the SRK-revocation one, an image signature that leaves the IVT, the boot data, the DCD or the entry uncovered, a boot data start that is not the self pointer minus the IVT offset, and the SRK table hash. With the signature functions replaced, it also covers the check that comes after them: only fill or signed bytes outside the CSF commands and their records, up to the end of the file, and no overlap among them. It reads the form of a CMS signature too: only fill after it in its record, no optional field, one digest algorithm, a content type that is an object identifier, and a signer identifier that names the verifying certificate. The `build-tests` check runs it. The signature, certificate and chain tests are in `tests/build/hab_verify_image_spsdk/test_hab_signing.py`, named and run like the signing tests above: they create two throwaway RSA-3072 key sets and sign synthetic NOR and eMMC images. They make wrongly signed images by calling `nxpimage hab export` directly with mismatched keys or certificates, or by changing bytes of a signed image (a small IMG certificate, an unknown certificate signature algorithm, an invalid SRK key), and delete everything. The check itself uses no SPSDK; it needs the `cryptography` package of that environment.

`tests/build/test_hab_fuse_record.py` tests the fuse record with the standard library: the record written from a synthetic SRK table, its refusals (a file that is not an SRK table, an entry that is not a whole RSA key of at least 2048 bits, an existing record, a damaged record or a version that is not the integer 1), and the refusals of its verify step that come before a signature check. The `build-tests` check runs it. `tests/build/hab_fuse_record_spsdk/test_hab_signing.py`, named and run like the signing tests above, signs synthetic images with two throwaway key sets, and NOR images with each of SRK 1 to 3, writes the record of the first set and checks that its SRK hash is the one SPSDK computes, that images of that set pass, that images of the other set fail, and that no key material reaches the record or the output.

`tests/build/test_boot_partition_image.py` tests the boot-partition image of two signed eMMC copies (`zephyr/boot/make_boot_partition_image.py`) on synthetic signed-layout copies with the standard library: placement, extraction, the note about bytes outside the copies and each refusal, among them a copy with an Unlock command or without exactly the commands of a release image. The `build-tests` check runs it. `tests/build/boot_partition_image_spsdk/test_hab_signing.py`, named and run like the signing tests above, signs two copies with a throwaway RSA-3072 key set, assembles and extracts them, and runs the structure checker and `hab_verify_image.py` on each copy. It also checks that `hab_verify_image.py` refuses the image as a whole and that a revocation image is refused as either copy.

`tests/build/test_hab_sign_provider.py` tests the signer strings of the signing step and the independent signature check that it runs before it writes an image, with stand-ins for the SPSDK commands and for the check and the standard library, so the `build-tests` check runs it. The tests that sign through a signature provider are in `tests/build/hab_signature_provider_spsdk/test_hab_signing.py`, named and run like the signing tests above. They use the test-only provider `tests/target/hab_signature_provider.py`, which calls no signing service, register it for SPSDK in a temporary directory, sign synthetic NOR and eMMC images with throwaway RSA-3072 key sets and delete everything.

### Secure boot settings and HAB signing checks

`scripts/check-secure-boot-settings.py --mcuboot-config <file> --app-config <file>` reads the resolved `.config` of both images of a sysbuild product build. It fails a build without the update agent's security counter check (gate G8), without signature validation, with MCUboot serial recovery, with a published MCUboot test key, or with fewer than two different trusted keys. With `--allow-serial-recovery`, for a build that does not ship, it accepts serial recovery whose settings are safe: a UART and no USB DFU, entry only without an image or by the retained boot mode, a session that, if the boot mode can be stored, ends after at most 15 minutes without a command, image states (to mark an uploaded image), and none of the extra commands. On the flash-disk driver (`CONFIG_CRUX_FLASH_DISK`) it also requires `CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE` and `CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY`, so that MCUboot erases in a session only. It cannot see the version of MCUboot, whether the zcbor module has a nesting limit (GHSA-jchr-4hhc-j9gj; the pinned one has none), or the risk assessment. A shipped unit with recovery needs all three. It reads ECDSA P-256 keys only and boots nothing. `tests/build/test_check_secure_boot_settings.py` tests it with stand-in keys. No CI job runs it on a build.

`scripts/check-hab-signing.py <unsigned image> --medium {nor,emmc}` HAB-signs a first-stage image with throwaway keys, verifies the signature, and requires a wrong root of trust and a changed image to be refused. It needs the pinned SPSDK and does not show that a boot ROM accepts the image. `tests/build/test_check_hab_signing.py` tests its logic without SPSDK; `tests/build/check_hab_signing_spsdk/test_hab_signing.py`, named and run like the signing tests above, runs it on synthetic images. The `boot-composition-emmc` check of `scripts/ci/checks.toml` runs it on the MCUboot image that `scripts/test-boot-composition-emmc.sh` builds. No CI check runs it on a NOR build.

### Boot composition: `scripts/test-boot-composition.sh`

This script builds, signs and checks the MCUboot RAM-load composition of [boot composition](../docs/boot-composition.md) for the RT1060-EVK Rev B. It is build only: it programs, boots, debugs and resets nothing, and it signs with MCUboot's published public test key, so its images must never be programmed to a board. It needs the Linux Dev Container and a workspace made by `scripts/bootstrap-zephyr.sh`. CI runs it in the `runtime` shard. It calls `tests/target/check_boot_images.sh` and `scripts/check-boot-config.py` on its own build; the approval of that wiring is recorded in the header of each of those two scripts.

Outside CI it changes your local workspace:

- It adds `+crux-boot` to `manifest.group-filter` with `west config` (keeping any filter already set) and runs `west update mcuboot`. The group filter stays on afterwards.
- It runs `pip install -r <workspace>/bootloader/mcuboot/scripts/requirements.txt -c <workspace>/crux/scripts/requirements-constraints.txt` into the Python given by `CRUX_PYTHON` (`python3` by default), because imgtool imports packages that the Zephyr requirements do not list.
- It writes under `build/zephyr/boot-composition/`.

It checks the bootloader and application configuration, that the signed image verifies with the public key, that a key of another type and images changed after signing are refused, the padded confirmed image size and the image inspector. It also prints a report-only FlexSPI closure listing that never fails the run. Use a throw-away workspace or virtual environment to keep the group filter and the pip installs out of your main one.

`scripts/test-boot-composition-emmc.sh` builds and checks the [eMMC boot composition](../docs/boot-emmc-boot-path.md). It is also build only, signs with the same public test key and changes the local workspace in the same way. CI runs it in the `storage` shard and then runs the [HAB signing check](#secure-boot-settings-and-hab-signing-checks) on the MCUboot image it built.

### Boot profile check

`scripts/check-boot-profile.py` judges a product build against a named boot profile, such as the bench boot profile. `tests/build/test_check_boot_profile.py` tests it on synthetic `.config` files, fake ELF bytes and stand-in keys in a temporary directory.

```sh
scripts/check-boot-profile.py --profile bench \
  --mcuboot-config <build>/mcuboot/zephyr/.config --app-config <build>/<application>/zephyr/.config \
  --mcuboot-elf <build>/mcuboot/zephyr/zephyr.elf [--mcuboot-image <eMMC boot image or signed binary>] \
  --development-key-digests <file outside the repository>
```

- **Profiles.** JSON files in `zephyr/boot/profiles/`. `--profile` is required. The five are `bench`, `qualification`, `with-serial-recovery`, `shipping` and `shipping-with-serial-recovery` ([which one to use](../docs/boot-overview.md#boot-profiles)). The check refuses a profile that is marked not yet defined, now `shipping-with-serial-recovery`. `--profile-dir` reads profiles from another directory.
- **Bench fails a build with:** MCUboot serial recovery (`CONFIG_MCUBOOT_SERIAL` and its options), USB DFU (`CONFIG_BOOT_USB_DFU`) or the firmware loader (`CONFIG_BOOT_FIRMWARE_LOADER`); a Zephyr shell (`CONFIG_SHELL`) in MCUboot or the application, because it has no login (the Crux console with its login, `CONFIG_CRUX_CLI_CONSOLE`, passes); signature validation off, or a signature type other than `CONFIG_BOOT_SIGNATURE_TYPE_ECDSA_P256`; `CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION`; `CONFIG_CRUX_UPDATE_AGENT_COUNTER` not `y` (gate G8); a published MCUboot test key or a development key in the MCUboot key files or in the MCUboot ELF or image bytes.
- **Qualification** is for a build that is tested before release and has no serial recovery. It fails a build for every reason that bench does, and also when MCUboot's fault-injection hardening is not at medium (`CONFIG_BOOT_FIH_PROFILE_MEDIUM`; the MCUboot default is off) or MCUboot trusts fewer than two different keys, the active and the standby key. A build that trusts a listed development key fails it, so it needs its own keys. The hardening level is a build setting: a pass does not show how a board resists a fault.
- **`with-serial-recovery`** is for a development or qualification build whose MCUboot has serial recovery. It has the rules of bench, but requires recovery with its safe settings, and leaves `CONFIG_MCUBOOT_HW_DOWNGRADE_PREVENTION` open. It is not for shipped units. **Until the zcbor pin in `west.yml` moves, use it for development builds only** ([GHSA-jchr-4hhc-j9gj](../docs/boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session)). The profile does not check this, and the host tests of serial recovery build MCUboot's own copy of zcbor, which has the nesting limit that the pinned one lacks. A profile cannot check the time limit of a session or the two flash-disk options, so also run the [settings check](#secure-boot-settings-and-hab-signing-checks) with `--allow-serial-recovery`.
- **`shipping`** is for shipped units, which have no serial recovery by default. It fails a build for every reason that qualification does, except the hardening level, which it does not judge yet. It also fails when the application is a development image, holds the update agent's service or manufacturing functions, MCUmgr image management or USB DFU, or when its file does not have `CONFIG_CRUX_MODULE=y`, as most source files do not.
- **`shipping-with-serial-recovery`** is refused, so no shipped build with recovery can pass, until `west.yml` pins a zcbor with a nesting limit and a reviewed change marks the profile defined ([reason](../docs/boot-overview.md#boot-profiles)). Its rules are tested in a copy that is marked defined. It has the rules of `with-serial-recovery` and `shipping`, but requires MCUboot's own counter check and the flash-area counter store that this check reads. Once it is defined, also run the settings check with `--allow-serial-recovery`. Its line "not cleared for shipping" is expected. [Limits of both shipping profiles](../docs/boot-overview.md#boot-profiles).
- **Development keys.** Their SHA-256 digests are never committed. `--development-key-digests` names a file with one digest per line. List each key by the SHA-256 of its public key, the SubjectPublicKeyInfo DER (`openssl pkey -in KEY -pubout -outform DER`), or of its 65-byte public point. A digest of a private key's DER matches only a `.config` key file that holds that same private key, never a key in the ELF or image bytes. A key file that gives no single ECDSA P-256 public key, such as a file with several keys, fails, because it cannot be cleared.
- **Exit status.** 0 passed, 1 a rule failed, 2 the check cannot run: no, an unknown or an undefined profile, an input missing or unreadable, an ELF that is not a whole ELF file (no ELF magic, an unknown class, byte order or version, a truncated header, or no program or section header table inside the file), or a tool missing.
- **Limits.** It reads files only and boots nothing, so a pass is not a board result. The key scan finds ECDSA P-256 public keys embedded as a DER SubjectPublicKeyInfo or a raw point, not Ed25519 or RSA keys; every defined profile therefore requires the ECDSA P-256 signature type, and a profile that admits another type gets no key evidence from the ELF or image bytes. Only the shipping profiles look for MCUmgr in the application, and only for its image management. No CI job or checks list runs it yet; adding it to one changes protected files and needs the owner's approval.

## Update agent: `update_agent/`

CTest runs the update agent's Host suites (`ctest --preset host-debug -R '^UpdateAgent\.'`) over test fakes of its ports and the image state contract's Host double. The fake digest and signature are not SHA-256 and ECDSA. `UpdateAgent.negative` offers tampered images, a signature by an untrusted fake key, truncated or malformed headers and metadata, and slot geometries that cannot hold the image; each must be refused with no medium operation and with the active slot, the staging slot, the attempt record and the state unchanged. `UpdateAgent.power_cut_replay.<geometry>` cuts the power at every medium operation of an attempt, in three ways, for each slot geometry in `tests/update_agent/CMakeLists.txt`; those geometries are provisional until [the product inputs that the secure boot development plan collects before it fixes the slot layout](../docs/plans/secure-boot-development-plan.md#6-decisions-the-owner-needs-to-make). Both run over a simulated medium and a hand model of the bootloader: they do not show how a real eMMC device or flash part behaves on a power cut, or what the real bootloader does. Rollback protection is off by default, and no suite runs it in MCUboot. `UpdateAgent.boot_counter` tests the functions behind [MCUboot's own check](../docs/update-agent-contract.md#mcuboots-own-check) over the real store code, a fake medium and stand-ins for MCUboot's headers; `tests/build/test_boot_counter_option.py` checks the option and the configurations that the build refuses. The update agent's experimental security counter check (gate G8) runs in `UpdateAgent.counter`, `UpdateAgent.power_cut.counter_on` and the `.counter_on` replays, over a fake counter store; `UpdateAgent.counter_off` shows the default build calls none of its ports, and `UpdateAgent.security_events` checks its security event provider against `crux_security_event_fake`. The provisioning and recovery functions are in the suites `UpdateAgent.counter`, `UpdateAgent.counter_provisioned` and `UpdateAgent.counter_recovery`; `tests/build/test_update_agent_service.py` checks their option, usage target and header. `UpdateAgent.cancel_race` and `.cancel_race.counter_on` run a cancel against the end of its attempt and the begin of the next one. `UpdateAgent.management.commands` and `.commands.counter_on` run the update commands on the real command line registry, File service and update agent over fakes, and `UpdateAgent.management.events` checks their security event provider; all are Host only. `UpdateAgent.reset_interlock` tests the reservation of the agent for a restart. `UpdateAgent.progress` and `UpdateAgent.management.progress` test the two Zephyr sources of the progress port over a recording stand-in; `tests/build/test_update_agent_key_port.py` and `test_update_agent_zephyr_ports.py` check the key header and which provider each combination of options builds. `UpdateAgent.counter_store` tests the two-copy store that the Zephyr flash-area provider uses, over a fake medium that cuts the power at every write and erase; the fake is not an eMMC device. The fuzz targets of the image parser in `update_agent/fuzz/` run without libFuzzer as `UpdateAgent.fuzz_image`, `UpdateAgent.fuzz_image_counter_on` and `UpdateAgent.fuzz_signature`: each replays its seed corpus and fixed mutations of every seed (bit flips, truncations, an appended byte, boundary values) and aborts on a broken property. `UpdateAgent.fuzz_seeds` checks that the committed corpus is what `seeds.c` builds from the test data. A build with `-DCRUX_HOST_FUZZ=ON` and Clang with libFuzzer adds the coverage-guided targets; `update_agent/fuzz/CMakeLists.txt` gives the commands. No CI check runs those yet, and the replay builds carry the sanitizers only in the `host-sanitize` preset.

`scripts/test-update-agent-native.sh` runs the agent on `native_sim` over its Zephyr providers and the real MCUboot bootutil library, including an image signed with a foreign ECDSA key, the change of the image signing key to the standby key and sampled power cuts on the flash simulator. A second configuration (`emmc.overlay`) puts the slots on the eMMC model through the `crux,flash-disk` driver at a write block of 512, keeps the attempt record on the flash simulator, and runs the same cases without the power cuts. It adds a case that checks the 512-byte write block, that `BOOT_MAX_ALIGN` covers it, and that the staged header block reads back.

`scripts/framework/check-update-image.sh native-sim` runs `tests/framework/update`, the update commands in a framework image: over six restarts of the simulated process, an operator installs and confirms a signed image on the serial console, a second image is reverted at the trial deadline, and the framework confirms it once it is healthy (the result of the part with the second image is recorded in the pull request that adds it); a second build shows that product code that calls the agent is refused. A hand model stands in for the bootloader.

## Execution and the periodic scenario

`tests/execution` compares the pinned native Zephyr/POSIX subset; its POSIX cases also run on Linux. `scripts/test-execution.sh` runs it on `native_sim` and cross-builds its native and POSIX profiles. `tests/time_periodic_core` verifies scenario-owned Time observations, recovery and monotonic phase logic. The boundary-negative and host-runner failure checks are under `tests/build`. Host CTest includes the finite periodic scenario. `scripts/test-time-periodic.sh` validates normal and RTC-absent `native_sim` compositions and cross-builds EVKB; its conditions are in [`tests/time_periodic/README.md`](time_periodic/README.md). `scripts/test-integrated-smoke.sh` runs `tests/integrated_smoke` on `native_sim`, cross-builds it and writes ROM and RAM reports.

`scripts/test-integration-probe.sh` runs the device, networking and integrated probe Zephyr scenarios and EVKB cross-builds, with Python validators on the captured simulation output. Physical device, network and integrated probe evidence comes from the `tests/target/capture_probe*.py` command-line runners on a controlled setup; they are not pytest tests and GitHub Actions does not run them. Their fixtures, commands, firmware identities and results are in the integrated board-run record that the [integration probe README](board_images/integration_probe/README.md) links.

`tests/native/deferred_output` runs the pinned Zephyr raw printk queue and UART backend on `native_sim`, including 64-bit output and a deliberately overflowing buffer. `verify_output.py` checks the handler logs and requires the shared loss validator to reject the real overflow marker.

## External application build boundary

```sh
python3 -m unittest discover -s tests/build -p test_external_application.py -v
```

The test copies `tests/external_application/` outside the Crux tree, then configures, builds and runs independent C17/C++17 parent projects that select Base/Time, Busy-wait, Thread/Time, Sync-only, Serial-only, Logging-only, System-only and Base-only. It checks that parent targets and tests stay functional, that compile commands and final ELF symbols match the selected components, and that missing, unsupported or conflicting provider selections fail. Copied Serial and Logging consumers run their PTY and policy scenarios under a parent with its own tests. The fixture uses public capabilities in portable targets and declares platform composition separately. See the [external application example](../docs/build.md#external-linux-application-using-crux-source).

## Testing a consumer application

Applications own their tests; the [build guide](../docs/build.md#testing-a-consumer-application) gives the entry point for each level. `consumer_poc/` is a worked example, kept working by `build/test_consumer_poc.py`:

```sh
python3 -m unittest discover -s tests/build -p test_consumer_poc.py -v
```

The test copies the consumer outside the Crux tree and builds and runs its unit and Host integration levels. It checks which components are built, that the unit level links no Crux target, and that a controlled policy defect (`-DCONSUMER_DEFECT_REBASE=ON`) fails both levels. These Host cases need no west workspace. The `native_sim` and functional levels are opt-in, and the `zephyr-software` workflow runs them. To run them yourself, use a west workspace with pytest installed:

```sh
CRUX_CONSUMER_POC_ZEPHYR_TESTS=1 python3 -m unittest discover -s tests/build -p test_consumer_poc.py -v
```

Hardware tests have no supported entry point. A wired-part scenario is built in CI and not run. [Hardware integration tests](../docs/build.md#hardware-integration-tests) says what each source says.

## Device-control tool

`build/test_device_control.py` tests [`tools/device_control`](../tools/device_control/README.md) with fake transports and scripted tools: its reset and flash gates, manifest checks, evidence retention and board lock. One test runs real `sudo` where it needs no password. No test uses hardware or a serial port. Host CI runs them on Linux; manual macOS runs are in the [recorded runs](../docs/evidence/test-foundation-tool/README.md).

## Product template

`tests/build/test_product_template.py` checks `templates/product` and the Core product sample `samples/core_product`: their C files and CMake use only public Crux names, and the template's manifest pins nothing Crux pins. It runs `check_domain_includes.py` on the sample's domain and on mutated copies, builds the domain on the Host with a fake port and `-Wpedantic`, and checks the shared-state example. Real west takes the template through `west init -l`, `west update` and `west crux-pins` against local repositories with no network, and runs the frozen-manifest flow and the routes of the guide. These cases skip without west or PyYAML. `scripts/test-product-template.sh <board>` runs them with `tests/build/test_crux_pins.py`, runs `west crux-pins` on Crux's own workspace, cross-builds the Core product sample there and runs it on `native_sim`. The Zephyr CI job runs it. The framework-based application template needs a workspace of its own: `tests/framework/template/run.sh` builds it in the framework's nightly checks. See the [Product Composition Guide](../docs/product-composition.md).

`tests/build/test_product_style.py` checks the [style kit](../templates/product/style/README.md) and the guidance that names it. `tests/build/test_product_standards.py` checks the advisory target-code analysis of the same kit, the product [contribution guide template](../templates/product/CONTRIBUTING.md) and the [driver review checklist](../docs/driver-review-checklist.md). Both run with stand-ins for clang-format, checkpatch and clang-tidy. Set `CLANG_FORMAT`, `ZEPHYR_BASE` or `CLANG_TIDY` to run the real tools instead of skipping those cases. The host CI job runs both.

## Frozen header warning

`tests/build/test_frozen_header_guard.py` checks the opt-in `#warning` of `<crux/thread.h>`, `<crux/sync.h>`, `<crux/serial.h>`, `<crux/gpio.h>`, `<crux/i2c.h>` and `<crux/spi.h>`. The headers are silent by default, even under `-Werror`. `CRUX_WARN_FROZEN_HEADERS` makes each warn once and name itself and `docs/choosing-an-api.md`, and `CRUX_INTERNAL_BUILD` silences it. On Linux the test configures Crux as a subdirectory and reads `compile_commands.json`: Crux's own sources carry `-DCRUX_INTERNAL_BUILD`, the consumer's do not, and no usage requirement exports it.

## Portable execution capability

`scripts/test-portable-execution.sh --host-only` runs separately configured C/C++ Thread-only and Sync-only consumers, firmware and runtime-shaped consumers, and their execution boundary checks. Final ELF symbol and compile-command checks reject the unselected provider. The full script also runs Zephyr `native_sim` and EVKB cross-builds for the combined and the two standalone configurations. It includes:

- `tests/thread/zephyr`: RTC-disabled Ztests of typed monotonic and sleep behaviour.
- `tests/sync/zephyr`: mutex priority inheritance, timeouts during other Sync calls, deferred wake-ups, thread switches after the native unlock, destroy while a wake-up is returning, and every mutex slot at the default and the largest pool.
- `tests/service_priority/zephyr`: the per-service priorities of Crux's service workers, at their defaults and moved. Its static half, `tests/service_priority/check_placement.py`, runs in the Host CTest set as `ServicePriority.*` (see [Priority map of Crux threads](../docs/thread-sync.md#priority-map-of-crux-threads)).

Common conformance and Host failure regressions run in the standard Host debug and sanitizer checks. See the [Thread/Sync contract](../docs/thread-sync.md) for semantics and provider limits.

`tests/time/busy_wait/` holds the Busy-wait tests: common and native error handling, counter conversion, unsupported-profile shims and a Linux integration. `scripts/test-time-busy-wait.sh` runs normal-ISR and IRQ-delivery Ztests on `native_sim` and cross-builds EVKB. See the [Time Busy-wait contract](../docs/time-busy-wait.md).

## Portable networking software slice

The [networking contract](../docs/networking-contract.md) defines the IPv4 client-only profile. `scripts/check-host.sh` includes deterministic and real Linux loopback tests. Run `scripts/bootstrap-networking-tests.sh` once to fetch Zephyr's pinned Picolibc test module into the external cache, then `scripts/test-networking.sh` for independent C/C++ consumers, real Zephyr loopback qualification and an RT1060 cross-build. The native fixture requires the embedded libc, so it cannot silently test Linux sockets. Its fixture servers use standard APIs outside the public client profile and are not consumer examples.

`scripts/test-networking-physical.sh` runs the private runner and oracle tests, the embedded-libc Zephyr instrumentation tests and a dedicated RT1060 cross-build; `--freeze` requires clean committed inputs and writes commit-specific image, provenance and ABI manifests. Neither mode accesses hardware. See [the preparation procedure](../docs/networking-physical-preparation.md).

## Portable Configuration software checks

The Host debug and sanitizer CTests include `Configuration.Conformance` (with the string cases of `string_conformance.c`), `Configuration.NoProvider` and `Configuration.ConsumerScenario`. Build-tool discovery runs the independent C17/C++17 consumer build. The storage gate runs the same cases on `native_sim` from `tests/configuration/zephyr`, and a string case on each of the two Settings backends. See [Configuration qualification](../docs/configuration-validation.md) for the manual `native_sim` and Settings source-wrapper probes.

## Status and configuration services

`scripts/test-mgmt-services.sh` runs the services on Host with and without sanitizers, their thread suites under ThreadSanitizer, their clang-tidy selection, a C and C++ consumer built from public headers, and `scripts/check-mgmt-services-boundary.py`. `ConfigService.*` and `MgmtStatus.*` run on the real Access core with fake ports and fault injection per status source. `MgmtStatus.openapi_schema` holds the service's JSON to the status schema in `web/api/openapi.yaml`; `MgmtStatus.source_mapping` and `MgmtStatus.real_sources` cover the thin providers against stand-ins and the real System, Time and Netif on Linux. The storage gate also runs `tests/native/mgmt_services` on `native_sim` with the real System, Time and Sync. See the [services contract](../docs/status-configuration-services.md).

## Web contract and HTTP adapter

| Command | What it runs |
| --- | --- |
| `scripts/test-web.sh host` | `Web.*` on the real web and Access cores with a fake transport, the boundary, generator and route review checks, and the `Web.*` Host suites below |
| `scripts/test-web.sh native` | The adapter on the real Zephyr server on `native_sim`, over plain HTTP on loopback |
| `scripts/test-web.sh target` | A compile for RT1060 on the TLS profiles; Mbed TLS runs in the PSA workflow, wolfSSL does not |
| `scripts/test-web.sh https` | The native suite over TLS on the management composition, with `tests/native/web_https`, on each profile: Mbed in the PSA workflow, Wolf locally |
| `scripts/test-web-session.sh native` | Login and sessions on the management composition over plain HTTP on `native_sim`, with the real Access core on its PSA ports; CI runs it in the PSA workflow |

`scripts/test-network-settings-native.sh` runs the Zephyr apply port of the network settings service (`tests/network_settings/zephyr`) on `native_sim`, on the loopback interface, so no address reaches another host. The Zephyr CI job runs it. The scenario `tests/framework/network_settings` runs the commands, a saved address across restarts and the listener on it in a framework image, a second configuration runs the start with DHCP and no server, a third keeps the default address when the storage cannot start and a DHCP server answers, a fourth sets, restarts and recovers a second interface, and a fifth repeats the DHCP run with the volume on a whole disk. `tests/framework/network_dhcp` runs the DHCP port with Zephyr's client against a small server in the test, and `tests/framework/network_second` the ports of two interfaces and the filter that keeps management off the second. The framework CI job runs them with the other scenarios.

The flood log ([contract](../docs/networking-contract.md#flood-log)) has the Host suite `ReceiveFlood.*`, for the rule that starts and ends a flood, and the framework scenario `tests/framework/network_flood`, which receives floods on a test Ethernet driver. Its second configuration, `.receive_limit`, runs them with the [receive limit](../docs/networking-contract.md#receive-limit), and two that need more than all the processor time. The scenario shows nothing about a board. `tests/build/test_netif_receive_limit.py` checks the options that the limit sets and refuses.

See the [web contract](../docs/web-contract.md), the [HTTPS composition](../docs/https-composition.md) and [web login and sessions](../docs/web-session.md). Session entropy in these tests is test-only.

Each route group has Host suites on the real Access core and services, with fake ports. An `*_openapi` suite holds the real answers to the schemas of `web/api/openapi.yaml`.

| Suites | Route group | Runner | Contract |
| --- | --- | --- | --- |
| `Web.session_*` | login and sessions | `scripts/test-web.sh host` | [Web login and sessions](../docs/web-session.md) |
| `Web.management_*` | status, configuration, account | `scripts/test-web.sh host` | [Web management APIs](../docs/web-management-apis.md) |
| `NetworkSettings.*`, `Web.network_*` | `GET` and `PUT /api/v1/network` | `scripts/test-network-settings.sh` (both presets with clang-tidy) | [Network settings service](../docs/network-settings-service.md) |
| `Reboot.*`, `Web.reboot_*` | `GET` and `POST /api/v1/system/reboot` | `scripts/test-reboot.sh` (both presets with clang-tidy) | [Reboot service](../docs/reboot-service.md) |

`tests/network_settings/validation-vectors.tsv` holds the firmware's checks and the TypeScript client's to the same lines. The reboot sleep is virtual, so the delay and the bounded wait are exact. `Reboot.pending` runs the wait against the real network settings and configuration saves, and `Reboot.start_faults` shows that a failed start gives back the mutex it created. `Web.reboot_no_service` shows that a composition without the service has no reboot route.

`tests/reboot/zephyr` builds the Host sources of the reboot and `Web.reboot_*` suites for `native_sim/native/64` over the Crux Thread and Sync Zephyr providers, with ASan and UBSan. `scripts/test-reboot-native.sh [--plain]` builds six images and runs them once per case, because Zephyr has no `fork()`; it fails if a suite lists a different number of cases from the Host source. `native_sim` runs one Zephyr thread at a time and has no ThreadSanitizer, so this is not a Host result; `Reboot.nodiscard` and the C++ header check stay Host only. See [the record](../docs/research/reboot-native-sim-stage-a.md).

## Packaged web assets

`scripts/test-web-assets.sh host` runs the packager's tests (`tests/build/test_web_assets.py`), `Web.assets_*` on the real web core for both content policies, clang-tidy, and the route review and boundary checks. `scripts/test-web-assets.sh native` builds `tests/native/web_assets` and runs its driver against the real Zephyr server on `native_sim`. The full Host build and `unittest discover tests/build` pick up the Host cases, and `zephyr.yml`, shard `io`, runs the `native_sim` image. See [web assets](../docs/web-assets.md).

## Portable File software slice

The [File contract](../docs/file-contract.md) and [qualification record](../docs/file-validation.md) cover the Linux Host provider. Host CTest includes `File.file_fault` and `File.file_host`, which uses an isolated temporary root. Public-only C17/C++17 consumers build with:

```sh
cmake -S tests/file_consumer -B build/file-consumers -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/file-consumers
ctest --test-dir build/file-consumers --output-on-failure
```

`tests/file/conformance.c` holds the cases that the Linux provider (`File.file_conformance_linux`), the in-memory fake (`File.file_conformance_fake`) and the simulator suites below run. `File.file_fake_faults` walks a power cut across each mutation of a sequence under the fake's own model. `File.file_line_files` covers the parameters of the private line files (`components/file/src/line_files.h`); `SecurityEventStore.*` covers their rotation, torn lines, faults and cuts.

[Root byte limits](../docs/file-contract.md#root-byte-limits) are in the shared cases too (`crux_file_conformance_limit`), so they run on the Linux provider, the fake, FatFs (`file_roots`), LittleFS on a block device (`file_littlefs_blk`) and Reliance Edge (`file_reliance`, under `scripts/test-storage-emmc.sh`). `File.file_limit` adds the fake-only cases: rounding and saturation, a root found above its limit, provider failures, and the count after a power cut and a new binding. `File.file_limit_linux` runs two writers and a creating and removing caller on one limited root of the Linux provider. `file_littlefs_blk` also fills a limited application root and then saves Configuration and a File in another root on the same volume, and `credential_littlefs` does the same and then saves a credential record and makes a key. No ThreadSanitizer run covers the limit, and the provider's unbind after a failed volume query or listing is tested on the fake only.

`scripts/test-file-service.sh` runs the file service on Host with and without sanitizers and builds a C and C++ consumer from its public headers; the host CI job runs it. `FileService.default` and `FileService.small_table` use the fake File provider and walk a power cut across every mutation of a commit and of the rename that recovery finishes. `FileService.with_access` runs it on the real Access core with fake ports.

`scripts/test-storage-simulators.sh` runs the VFS/LittleFS and FatFs File suites on 32/64-bit `native_sim` (the LittleFS ones on a flash simulator, `tests/native/file_littlefs`, and on a RAM disk, [below](#littlefs-block-device-file-on-native_sim)), the Settings/NVS Configuration suite on 64-bit `native_sim`, and the Configuration source-staging regressions. It needs the pinned west workspace with LittleFS and FatFs and a Host compiler with 32-bit development libraries. The Zephyr CI workflow runs it.

### LittleFS block device File on `native_sim`

| Suite | Runner | What it shows | Record |
| --- | --- | --- | --- |
| `tests/native/file_littlefs_blk` | storage gate | `CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV` on a RAM disk: the File contract and additions, a failed handle that closes with its error, a mount that never formats a blank or damaged disk (and a control that does), and Configuration saving on the same volume, with the removal of the settings files | [File contract](../docs/file-contract.md#littlefs-block-device-mapping) |
| `tests/native/credential_littlefs` | storage gate | The credential store's contract on that provider, with the test-only protection | [Credential store](../docs/credential-store.md#tests) |
| `tests/native/emmc_powercut`, workloads W4, W5, W8 and W8C with `--fs littlefs` | storage gate | Power-cut replay on the eMMC simulator: Settings saves, File appends and File replaces, with controls that must fail. Model results, not device evidence | [Evidence plan](../docs/plans/littlefs-power-cut-evidence-plan.md) |
| `tests/framework/factory_reset_boot_data` | the framework's Twister run ([scenarios](../docs/framework/native-setup.md)) | A factory reset of the framework beside two image slots, the stored minimum security counter and the attempt record, on the eMMC simulator: their bytes stay. Model result | [README](framework/factory_reset_boot_data/README.md) |
| `tests/framework/persistent_volume` | the framework's Twister run ([scenarios](../docs/framework/native-setup.md)) | `CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK` and `CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP` on the eMMC simulator, with image slots on the same disk: a power cut at each write and flush command of one upload and one removal, no write to a blank, damaged or temporarily unreadable volume, the preparation of a blank one, and the [log files](../docs/framework/capabilities.md#log-files): on by default, the same power cuts during a change of files, a volume that is too small and one that does not mount. The cut is between two commands, from one start state, in one process; a cut inside a command, which could damage a page, is not modelled | [File contract](../docs/file-contract.md#littlefs-on-a-flash-disk-partition) |
| `tests/zephyr/file_littlefs_link` | `scripts/test-file-rt1060-compile.sh` | The provider and Configuration link for the RT1060-EVKB microSD disk; the image is never flashed | [File contract](../docs/file-contract.md#littlefs-block-device-mapping) |

The storage gate is `scripts/test-storage-simulators.sh`. A remount inside one process is not persistence evidence.

### FatFs File on `native_sim`

| Suite | Runner | What it shows | Record |
| --- | --- | --- | --- |
| `tests/native/file_fatfs`, `file_roots` | `scripts/test-storage-simulators.sh` | The File contract and the roots, stat, size, rename and listing additions on real FatFs over a RAM disk, including corrupted media that is never formatted | [File validation](../docs/file-validation.md) |
| `tests/native/file_fatfs_persist` | `scripts/test-file-persistence.sh` (not in CI) | Separate processes on a `zephyr,flash-disk` backed by a host file: acknowledged files survive the next process and a `SIGKILL` between updates, and a deliberate acknowledge-before-durable defect is reported | [File validation](../docs/file-validation.md) |
| `tests/zephyr/file_fatfs_compile` | `scripts/test-file-rt1060-compile.sh` | The SD card FatFs composition compiles for `mimxrt1060_evk@B//qspi`, Rev C and the hyperflash variant; it is refused when the `zephyr,sdmmc-disk` node is disabled; the File object compiles on the fictional RT1062 board `tests/zephyr/board_fixture` | [microSD composition](../docs/microsd-composition.md) |
| `tests/native/file_sd_composition`, `file_sd_check` | storage gate | The microSD mount sequence and the write/read/restart check of `samples/boards/nxp/mimxrt1060_evk/sd_card_file` on a RAM disk named `SD` | [microSD physical runs](../docs/evidence/microsd-physical/README.md) |
| `tests/native/file_sd_probe`, `file_sd_interrupt`, `file_sd_replace`, `file_sd_settings_recover` | storage gate | The logic and host scripts of the physical-gate board images `tests/board_images/sd_card_*`, and the Settings File recovery step, against scripted boards and a RAM disk; the images are only linked in CI | [power cut](../docs/evidence/microsd-power-cut/README.md), [replace cut](../docs/evidence/microsd-replace-cut/README.md) |
| `tests/native/configuration_settings_file` | storage gate | The Zephyr Settings File backend on a FatFs RAM disk with injected I/O faults, on build-local corrected copies of three backend sources; a control on the unpatched backend must fail the cases that expose its defects | [Configuration qualification](../docs/configuration-validation.md) |

A remount inside one process and a simulated cut are not persistence or power-loss evidence about a card.
The sample that these suites cover is in the [samples overview](../samples/README.md), and the board images are in [Test-only scenarios and board test images](#test-only-scenarios-and-board-test-images).

### eMMC simulator on `native_sim`

`tests/support/emmc_sim` is a `native_sim` SD host driver that behaves as one eMMC device, so that the unmodified `drivers/disk/mmc_subsys.c` and `subsys/sd` run without hardware. It cannot be selected on a target. The simulator is a model written from the stack's needs: it has no timing and no wear model, and a process exit is not a power loss. Results show how the stack behaves against that model, not how an eMMC device behaves. `scripts/test-storage-emmc.sh` runs the suites below, except where a row names another runner, and requires the executed cases of each scenario; the Zephyr CI workflow runs it and `scripts/test-file-emmc-compile.sh`, each after enabling the `crux-reliance` group ([shards](../docs/ci-zephyr-shards.md#shards)).

| Suite | What it shows | Record |
| --- | --- | --- |
| `tests/native/emmc_stack` | Initialisation, geometry, reads and writes, unaligned buffers, bounds, injected faults, and the cache flush correction `CRUX_MMC_CACHE_FLUSH` of [`patches/zephyr`](../patches/zephyr/README.md); a sync flushes only when the option is on | [Composition](../docs/emmc-reliance-composition.md) |
| `tests/native/emmc_restart` | Separate processes on the host file: data on the medium outlives the process and cached data does not | [Composition](../docs/emmc-reliance-composition.md) |
| `tests/native/emmc_flash_disk`, `tests/native/emmc_flash_disk_init`, `tests/native/emmc_flash_replay` (run by `scripts/test-emmc-flash-disk.sh`, in CI) | The prototype flash-API driver over the MMC disk (`zephyr/drivers/flash/flash_disk.c`, off by default) in five profiles (`cached`, `nocache`, `read_only`, `refuse_erase`, and `flush_control`, a control without the flush) and a partition beyond the disk; `test_build_guards.py` checks that the build refuses an unsafe configuration; the replay runs the update steps of RAM load with revert through the flash map and the driver, checks the trace against the trailer replay record and requires P1 to P6, and a build without the flush must lose an acknowledged confirm | [Prototype](../docs/boot-emmc-backend-prototype.md), [Trailer replay](../docs/evidence/boot-emmc/trailer-replay/README.md) |
| `tests/native/emmc_flash_disk_recovery` (run by `scripts/test-emmc-flash-disk.sh`, in CI) | The same driver with erase refused except in a serial recovery session: the test reports each status of MCUboot, and only the start of a session lets an erase through. MCUboot itself is not in the test. `tests/build/test_flash_disk_recovery.py` checks the same on the host, and the build refusals | [Prototype](../docs/boot-emmc-backend-prototype.md#erase-in-a-serial-recovery-session) |
| `tests/native/emmc_flash_disk_fault` (run by `scripts/test-emmc-flash-disk.sh`, in CI) | The same driver when the simulator fails the reads or writes of chosen sectors, here an image trailer (`emmc_sim_fail_range`): the call fails, its neighbours do not, and a failed write leaves its data stored or not. A fault meets every user of the sectors, and the simulator's counters include the failed commands | [Prototype](../docs/boot-emmc-backend-prototype.md#how-to-run-the-tests) |
| `tests/native/emmc_boot_protection` (no script runs it yet; run it with Twister) | The same driver's read of the write protection of the boot partitions (`CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION`): one read command at init, each value of the status byte, and a failed or implausible read or a disk that is no eMMC as unreadable. Without the option, init sends no command. The simulator has the register and no boot partitions | [Boot protection report](../docs/update-agent-contract.md#boot-protection-report) |
| `tests/update_agent/boot_protection_native` (no script runs it yet; run it with Twister; it needs MCUboot and TF-PSA-Crypto) | The update agent's report in one image, from the simulator's register to the line in the Zephyr log: none when both boot partitions are protected, and one for a boot when one is not or when the state cannot be read | [Boot protection report](../docs/update-agent-contract.md#boot-protection-report) |
| `tests/native/file_reliance` | Reliance Edge behind the Zephyr VFS on a RAM disk `MMC`: the adapter, and the File contract and additions at offset 0 and at an offset volume. A volume with another value in its stored format or another size is refused and not written; no access leaves the volume. The formatted volume is byte for byte that of the earlier offset handling (`.layout`, `.layout_volume_table`), and a file of 16 MiB is written, replaced and read back (`.large_file`) | [File contract](../docs/file-contract.md#reliance-edge-on-a-flash-disk-partition) |
| `tests/native/framework_reliance_volume` | The framework with its volume on Reliance Edge, on a partition beside two image slots: the framework mounts it; a power cut at each write and flush command of one upload and one removal; no write to a blank, damaged or temporarily unreadable volume; the preparation of a blank one; accounts and an upload through the services, which a second process finds again, with the log files; a full volume. It needs Mbed TLS, TF-PSA-Crypto and picolibc, which the runner fetches by name. No SSH, so no SFTP | [File contract](../docs/file-contract.md#reliance-edge-on-a-flash-disk-partition) |
| `tests/native/file_emmc_composition` | The mount sequence of `samples/boards/nxp/mimxrt1060_evk/emmc_file`: unchanged-medium and blank-medium checks, fail-closed start, a sync reaches the persistent image | [Composition](../docs/emmc-reliance-composition.md) |
| `tests/native/configuration_settings_reliance` | The Settings File suite on Reliance Edge over a RAM disk, with the real provider and a control on the unpatched backend | [Composition](../docs/emmc-reliance-composition.md) |
| `tests/native/configuration_settings_littlefs` (run by `scripts/test-storage-simulators.sh`, in CI) | The same suite on LittleFS over a block device, with the real provider and a control on the unpatched backend | [Composition](../docs/emmc-reliance-composition.md) |
| `tests/native/emmc_powercut` | Power-cut replay on FatFs and Reliance Edge for workloads W1 to W4 and W8 (a file replaced through the Crux File provider), at chosen cut points under four models, with controls that must fail; the LittleFS replays (W4, W5, W8) run from `scripts/test-storage-simulators.sh` | [FatFs](../docs/evidence/emmc-reliance/replay-fatfs/README.md), [Reliance Edge](../docs/evidence/emmc-reliance/replay-reliance/README.md), [Settings](../docs/evidence/emmc-reliance/replay-settings/README.md), [File replace](../docs/evidence/emmc-reliance/replay-file-w8/README.md) |
| `tests/native/reliance_stage_a` | The five Stage A images of the [eMMC physical gate](../docs/emmc-reliance-physical-gate.md) on the simulator with the disk named `SD`; it exercises application logic, the File provider and Reliance Edge, not the SD host driver or a card | [Physical gate](../docs/emmc-reliance-physical-gate.md) |

`scripts/test-file-emmc-compile.sh` links `samples/boards/nxp/mimxrt1060_evk/emmc_file`, the `tests/board_images/sd_card_power_cut_sequence` images and `tests/zephyr/framework_reliance_link` (the framework with its volume on Reliance Edge) for the RT1060-EVKB, reads each generated `.config`, and checks which drivers, the formatter and the entry points are linked. Configurations without the cache flush, with the fixture-only controls or in the wrong place must fail at CMake. It needs the optional west group `crux-reliance`, builds no image that is kept, and runs nothing; the sizes of the `emmc_file` images are in the [link record](../docs/evidence/emmc-reliance/rt1060-link/README.md).

## i.MX RT TRNG driver model

`tests/native/entropy_mcux_trng/test_driver.py` compiles the patched TRNG driver on the Host against a model of its registers, the `k_mutex` and a preempting second caller. The `zephyr-storage` CI job runs it. It is a model result, not a board run. See [patches/zephyr](../patches/zephyr/README.md#imx-rt-trng-driver-lock).

## Monotonic timing

Time owns typed monotonic observation and deadlines, and Thread owns sleep. Their common and Linux error, rounding, overflow and early-wake tests run with the Host checks, including `Thread.TypedLinuxIntegration`. Native 128-Hz deadline and ISR checks are in `tests/thread/zephyr_fractional`, which `scripts/test-messaging.sh` runs with the periodic timing consumer in `tests/messaging_consumer`. `tests/build/test_consumer_boundary.py` checks that the Queue targets are absent. See the [messaging contract](../docs/messaging-contract.md).

## GPIO

`GPIO.Host` runs a native-free input consumer against an in-memory provider; `GPIO.NativeStatus` maps native driver results to Crux statuses. A `native_sim` Ztest uses Zephyr GPIO emulation for logical state, Devicetree active-low inversion, argument errors and interrupt-context rejection. `tests/gpio/zephyr_failure` reaches native driver failures through the emulator with Zephyr assertions disabled. `scripts/test-gpio.sh` rejects missing, disabled and malformed Devicetree selections and an unsupported provider, and cross-builds the portable consumer for RT1060-EVKB (user button, and Arduino header D2 from `tests/gpio/evkb/compositions`) and RT1170-EVK revision A. A controller that is not ready cannot be induced with the emulator. See the [GPIO contract](../docs/gpio-contract.md).

## I2C

`I2c.HostContract`, `I2c.PortableFaults` and `I2c.NativeStatus` cover the loopback provider, the portable layer against a register-device provider with injected failures, and the native-result mapping. A `native_sim` Ztest uses Zephyr's I2C emulation for repeated-start shape, error mapping and interrupt-context rejection. `tests/build/test_i2c_composition.py` rejects a missing alias, a disabled selection and an unsupported provider. The consumer `tests/i2c/consumer/tmp117.c` runs against a model of the sensor's registers (`I2c.Tmp117Consumer`) and on `native_sim` (`tests/i2c_consumer_zephyr`). The model is written from the data sheet; no part has been used. `scripts/test-i2c.sh` runs these and cross-builds `tests/i2c/evkb` for both boards. See the [I2C contract](../docs/i2c-contract.md).

## SPI

`Spi.HostContract`, `Spi.PortableFaults` and `Spi.NativeStatus` cover the loopback provider, the portable layer with injected failures, and the native-result mapping. A `native_sim` Ztest uses Zephyr's SPI emulation for full-duplex data, Devicetree transfer settings, error mapping and interrupt-context rejection. `tests/build/test_spi_composition.py` rejects a missing alias, a disabled selection, a peripheral that holds chip select, half-duplex, TI frame format and an unsupported provider. The consumer `tests/spi/consumer/spi_flash_id.c` reads a JEDEC identification as one full-duplex exchange (`Spi.FlashIdConsumer`, and `tests/spi_consumer_zephyr` on `native_sim`). The flash model follows data sheets; no part has been used, and chip-select behaviour is the Crux contract, not observable on `native_sim`. `scripts/test-spi.sh` runs these and cross-builds `tests/spi/evkb` for both boards. See the [SPI contract](../docs/spi-contract.md).

## Portable Serial

`scripts/test-serial.sh --host-only` runs independently authored public C17/C++17 consumers and the serial scenario against disposable PTYs. The default command also runs UART-emulator and native ownership suites and cross-builds the EVKB fixture. The Host consumer selects `CRUX_BUILD_SERIAL` and `CRUX_BUILD_TIME` with an explicit Time provider through the root entry point. The composition test also compiles Serial on the fictional RT1062 board of `tests/zephyr/board_fixture` (LPUART3), where the mode, owner and resource checks still refuse. See [Serial qualification](../docs/serial-validation.md).

The Serial, Settings (`tests/native/configuration_settings`) and NVS startup (`tests/native/nvs_startup`) fixtures wrap a device in a proxy whose API table is outside the linker section that Zephyr checks with `CONFIG_DEVICE_API_ASSERT`. They build with it off, so they do not exercise that check.

## Portable Logging

`scripts/test-logging.sh --host-only` runs the independent C17/C++17 consumer and scenario checks. The full script also checks rejected native compositions, UART-emulator output and the revision-B EVKB cross-build. Its composition test compiles Logging on `tests/zephyr/board_fixture` (LPUART2, next to Serial on LPUART3), and builds `tests/logging/zephyr` with each wrong [log source declaration](../docs/logging-contract.md#product-log-sources) of its `src/refused`, which the build must refuse. Logging-only external profiles verify public usage and the exclusion of unrelated components. Root Host tests include `Logging.*`. See [Logging validation](../docs/logging-validation.md).

The [file log](../docs/logging-contract.md#file-log) has the Host suites `Logging.File.*`: the queue, and when lines are written, what they say and what a failure or a power cut leaves, with the File fake and a clock that the test sets. The full script also runs `tests/logging/zephyr/file` on `native_sim`, on LittleFS and on FatFs over a RAM disk: the backend, the thread, storage that hangs or fails, and the panic. It does not cover Reliance Edge, and it cuts no power: `tests/native/framework_reliance_volume` and `tests/framework/persistent_volume` do ([above](#littlefs-block-device-file-on-native_sim)). `tests/framework/log_file` runs the framework's commands, roles, settings and factory reset over six boots, looks for known secrets in the files, and holds a write to the medium.

The [remote syslog](../docs/logging-contract.md#remote-syslog) output has the Host suites `Logging.Syslog.*`: the frames, and when it connects, what it sends, what a loss leaves and what it refuses. The full script also runs `tests/logging/zephyr/syslog` on `native_sim`: the backend, the thread, start, stop and the panic, over a server that the suite plays itself, without TLS. `scripts/test-syslog-tls.sh` runs `tests/logging/syslog_tls` with wolfSSL against TLS servers in Python: right and wrong fingerprints, authorities, names, dates, kinds and sizes of key, SHA-1 signatures, and a certificate without its key; TLS 1.3, 1.2 and 1.1; servers that close, do not answer, do not read or never stop sending; a device without free network buffers; and what a connection leaves in memory. It makes its keys and certificates for each run. Default CI does not run it, because it does not build wolfSSL: start the [wolf suites](../docs/ci.md#wolf-suites) for a change of the TLS connection or of the wolfSSL pin.

## Portable System Health and Reset

The root Host suite includes the common lifecycle and real Linux monotonic-provider tests. `scripts/test-system.sh --host-only` runs independent C17/C++17 consumers and scenario policy checks; the full script adds native ownership and configuration, `native_sim` mappings and the revision-B EVKB cross-build. Its composition test compiles System on `tests/zephyr/board_fixture` with WDOG1 and on an RT1064 board, and checks that a watchdog node of another driver is refused. Normal Host reset and reset-cause services are unsupported. See [System validation](../docs/system-validation.md).

`tests/system/zephyr/native_sim_watchdog` is a console-harness scenario that restarts its own process on a missed feed and shows the boot cause, a feed cycle, a missed feed and the second boot with the cause SOFTWARE. `tests/consumer_system` runs the same scenario as an out-of-tree product; `scripts/test-consumer-system.sh` builds, checks and runs it, and `scripts/test-system.sh` calls it. See its [README](consumer_system/README.md).

## Portable Access control

The root Host suite runs `tests/access` as `Access.*` with fake ports, a controllable clock and fault injection. The fakes exist only when Crux builds its own tests. `scripts/test-access.sh` also runs them under the sanitizer preset, runs clang-tidy and runs `scripts/check-access-boundary.py`, which builds `tests/access_consumer` in both directions: a project cannot reach the adapter header, and a service that links the adapter target privately is accepted. No real provider exists, so none of this covers entropy, storage or timing on a target. See the [Access contract](../docs/access-contract.md).

`python3 tests/native/access_wolfpsa/run_access_wolfpsa.py --workspace <west workspace> --output <folder>` runs Access, the credential store and the security events on wolfPSA on `native_sim`, twice on one disk, and checks that the build refuses a Wolf image whose lock would not lock. It needs Linux and the `crux-secure-management` group. No workflow runs it, so run it by hand.

`tests/bench_first_account` runs `BenchFirstAccount.provision` on the same fake ports for the [first account of the RT1060-EVKB bench image](../docs/rt1060-bench-first-account.md). The password file rules and the scan for the password in build outputs are Python tests (`tests/build/test_bench_first_account_file.py`, `test_bench_first_account_build.py`) that make every password at run time.

## Portable command line

The root Host suite runs `tests/cli` as `Cli.*` with a scripted transport, a recording event port, a scripted Serial, and either a scripted access control or the real `crux_access` on its fake ports. `scripts/test-cli.sh` also runs them under the sanitizer preset, runs clang-tidy, `scripts/check-cli-boundary.py` (which builds `tests/cli_consumer` both ways) and `scripts/check-cli-session-commands.py`, the tests of the build's command list in `tests/build/test_cli_commands.py`, and the shell rule's Host tests in `tests/build/test_management_shell.py`. `scripts/test-cli.sh --zephyr`, in the Zephyr CI job, runs `tests/build/test_cli_composition.py`: refused compositions, accepted ones built on `native_sim`, and `tests/zephyr/cli_serial_compile` linked for the RT1060-EVKB with LPUART3.

The build of each image with the serial console lists and checks its commands with `scripts/check-cli-commands.py`. `tests/native/cli_console/modules/run.sh` builds `native_sim` images whose modules register commands, compares each list with the expected one, runs the commands, and requires the wrong images to be refused. `tests/native/cli_console/run.sh` runs it, and `scripts/test-management-module.sh`, in the PSA workflow, runs that. See the [command line contract](../docs/cli-contract.md).

## Command line over SSH

`Ssh.cli_*` in the root Host suite run the entry points in `tests/ssh/cli`. `Ssh.cli_session` compares them through the fake provider with the real serial console byte for byte, `Ssh.cli_real_access` runs them on the real `crux_access` core, `Ssh.cli_concurrency` shows one stuck client holding only itself, and `Ssh.cli_entry_symbols` reads what the object files can reach. `tests/ssh/cli/test-compile.sh`, in the Zephyr CI job, compiles them for `native_sim` and the RT1060-EVKB with no wolfSSH. `tests/ssh/cli/test-openssh.sh` runs them on the wolfSSH provider against a real OpenSSH client on `native_sim`; it needs the optional stacks, so no default workflow runs it. `tests/ssh/cli/test-thread-sanitizer.sh`, in the host CI job, runs `Ssh.cli_concurrency` under ThreadSanitizer. See [the CLI over SSH](../docs/cli-over-ssh.md).

## Portable credential store

The root Host suite runs `tests/credential` as `Credential.*`, on the File fake and on the Linux File provider. The protection in these suites is **test only** (a CRC in place of a tag and a keystream that is not encryption), exists only in a test composition, and `Credential.credential_production_refuses` shows a product build refusing it. The fault suites cut power before each File operation, each sector and each byte of every save, on a medium model. `scripts/test-credential.sh` also runs the sanitizer preset, clang-tidy and `scripts/check-credential-boundary.py`. `tests/native/credential_fatfs` and `credential_littlefs` run the conformance cases on real FatFs and on LittleFS over a RAM disk under `scripts/test-storage-simulators.sh`. See the [credential store](../docs/credential-store.md).

## Portable Security events

The root Host suite runs `tests/security_event` as `SecurityEvent.*`. Most suites control the clocks and the log through linker wraps; `rejections`, `read`, `waits` and `secrets` use the real Access core and provider, and `integration` links the product cores with real Logging, Thread, Sync and Time. `crux_security_event_fake` is a recording fake of the public contract for consumers' Host tests. `scripts/test-security-event.sh` also runs the sanitizer preset, clang-tidy and `scripts/check-security-event-boundary.py`. On `native_sim` the events run in `tests/native/management_composition` and `tests/native/management_services` (see [Management composition on `native_sim`](#management-composition-on-native_sim)). See the [Security event contract](../docs/security-event-contract.md).

The [file store](../docs/security-event-contract.md#file-store) has its own Host suites, `SecurityEventStore.*`. `scripts/test-security-event-store.sh` runs `tests/native/security_event_store`, the store on LittleFS over a RAM disk, on both `native_sim` widths; the Zephyr CI job runs it. It cuts no power.

## TLS certificate

The root Host suite runs `tests/tls_certificate` as `TlsCertificate.*`: a stateless parser suite, service suites on the real Access core with fake credential, hash, signature and random ports, and `tls_certificate_store` on the real credential store. `scripts/test-tls-certificate.sh host` also runs the sanitizer preset and clang-tidy. Where CMake finds OpenSSL's headers, `tls_certificate_differential` holds the parser to OpenSSL's decoder on 300,000 seeded mutations. `scripts/test-tls-certificate.sh psa` builds `tests/tls_certificate/psa` on TF-PSA-Crypto and checks a real key's certificate, request and PKCS #8 key with OpenSSL, including a TLS 1.3 handshake; CI does not run it. On `native_sim`, the image `tests/native/management_services` generates a certificate at first boot and loads it at the second. See the [TLS certificate design](../docs/tls-certificate.md).

## Web frontend

The web frontend has its own tools under `web/` and needs Node.js. Its commands, including the checks and browser tests that `.github/workflows/web.yml` runs, are in the [web guide](../web/README.md). The specification lint is `scripts/check-management-api.sh` with `python3 -m unittest discover -s tests/management_api`.

## SSH provider

The standard Host CTest includes `Ssh.ProviderConformance` (the cases in `tests/ssh/conformance.c` against a fake provider), `Ssh.ConformanceCatchesDefects` (each deliberate defect must fail its named case), `Ssh.Boundaries` (`scripts/check-ssh-boundaries.py`, with `tests/build/test_ssh_boundaries.py` showing it rejects each violation), `Ssh.FakeProvider`, `Ssh.AttachmentDouble`, `Ssh.CallbackTable`, `Ssh.admission` (which connection makes room for a new client: every state of up to four slots, and clients that reconnect without a pause), `Ssh.wait` (how long a provider's loop waits for a client that is silent, never stops sending, or does both) and `Ssh.server` (the start and stop of `<crux/ssh_zephyr.h>` on the fake provider: each result, `CRUX_ERR_BUSY` for a start, stop or fingerprint read made from a provider call inside another, and the host key buffer wiped on every path). The fake runs every callback on the calling thread, so it shows no concurrency, timing or protocol behaviour.

The runners below need the optional `crux-secure-management` west group, and no default workflow runs them. The manual [wolf suites](../docs/ci.md#wolf-suites) run `scripts/test-ssh-mbedtls.sh`:

| Runner | What it shows |
| --- | --- |
| `scripts/test-ssh-wolf-settings.sh` | `tests/zephyr/ssh_wolf_probe` compiles for `mimxrt1060_evk@B//qspi` and `native_sim/native/64`, with negative controls; its file port refuses every operation. See [the SSH provider contract](../docs/ssh-provider-contract.md) |
| `scripts/test-ssh-sftp-openssh.sh` | OpenSSH against the unedited wolfSSH SFTP handlers on Linux, through the real port and file service, replaying the requests of WinSCP |
| `scripts/test-ssh-sftp-native.sh` | The same cases on `native_sim` through the wolfSSH provider, the real file service and FatFs; `scripts/test-ssh-sftp-compile.sh` compiles the real operations for the target. See [the SFTP design](../docs/sftp-design.md) |
| `scripts/test-ssh-provider.sh` | The wolfSSH provider: conformance with a scripted client, a real OpenSSH client over the native socket offload, how it closes a connection on Zephyr's own TCP, repeated boots with the host key from the credential store on its PSA ports, resource use, an RT1060 compile, and a refusal of Mbed TLS beside wolfSSL's TLS. `Ssh.wire` and `Ssh.wire_mutations` check client input with seeded mutations against an oracle. See [the wolfSSH provider](../docs/ssh-wolf-provider.md) |
| `scripts/test-ssh-mbedtls.sh` | SSH on wolfCrypt beside HTTPS and PSA Crypto on Mbed TLS ([ADR-0034](../docs/decisions/0034-mbed-tls-with-wolfcrypt-for-ssh.md)), on an unmodified Zephyr: the integrated image with its symbols and SBOM, the provider's conformance and OpenSSH cases, a host key stored by the Wolf profile, an entropy device that fails, and a missing device identity. See [the image on Mbed TLS](../docs/ssh-integrated-image.md#the-image-on-mbed-tls) |
| `scripts/test-template-web-ssh.sh` | The product template with `-DFILE_SUFFIX=web_ssh`, web management and SSH in one image: the template as shipped starts both, and `tests/native/framework_web_ssh` drives HTTPS, `ssh` and `sftp`, also at once, against the same configuration and checks its heaps and key slots against their peaks. See [the template](../templates/product/README.md#https-and-ssh-in-one-image) |

`Ssh.sftp` runs the SFTP operations through the fake provider on the real file service and Access core, and `Ssh.sftp_port_shape` calls the port's macros as wolfSSH does.

`tests/framework/ssh` runs the framework with SSH and SFTP on `native_sim` and drives it with the host's OpenSSH client. No CI job runs it; its [README](framework/ssh/README.md) gives the west groups and the commands to run it by hand.

## PSA Crypto qualification

`tests/psa_crypto` holds provider-neutral PSA Crypto conformance cases, a standalone Linux Host project, a `native_sim` Ztest app and two stub providers that prove the cases can fail. `provider_declarations.cmake` states what each provider does not support or fails, and the harnesses compare it with the run in both directions. `scripts/test-psa-crypto.sh [host|zephyr|target|all]` needs the optional `crux-secure-management` group. `host` runs the controls and both providers with and without sanitizers, `zephyr` runs Twister on `native_sim/native/64`, and `target` compiles both providers for `mimxrt1060_evk@B//qspi`. The `psa-crypto` workflow runs all three with `tf-psa-crypto` as the second argument, because a default workflow must not select the GPL stacks; wolfPSA runs locally only. See the [qualification record](../docs/psa-crypto-qualification.md) and the [design](../docs/psa-crypto-design.md).

`tests/psa_entropy` shows what Zephyr's Mbed TLS glue does when the entropy device fails, on a `native_sim` application over a test entropy device, in three Twister configurations that `scripts/test-psa-crypto.sh zephyr` runs. See [Entropy failure](../docs/psa-crypto-qualification.md#entropy-failure).

`tests/native/tcp_isn` shows what Zephyr's TCP stack does when the key read or the PSA hash of the initial sequence number fails, with the Crux module (refused) and without it (the negative control on upstream `tcp.c`). `scripts/test-tcp-isn.sh` runs both and a drift check, and the `psa-crypto` workflow runs it. See [patches/zephyr](../patches/zephyr/README.md#default-images-at-the-pin).

`tests/zephyr/net_rx_stack` measures how much stack Zephyr's network receive thread uses for an incoming TCP connection, on an emulated Cortex-M3 (`mps2/an385`, the QEMU of the Zephyr SDK) with TF-PSA-Crypto and with wolfPSA. It fails when less than a quarter of the default stack is left, or when TF-PSA-Crypto does not seed its random generator again in that thread, its deepest call path. `native_sim` cannot show this, because its threads run on stacks of the host. `scripts/test-net-rx-stack.sh` runs both cases, which need the optional `crux-secure-management` group. The `psa-crypto` workflow runs it with `tf-psa-crypto` as the argument; wolfPSA runs locally only. See [`CONFIG_NET_RX_STACK_SIZE`](../docs/networking-contract.md#tuning-and-limits-for-products).

`tests/native/mqtt_publisher` runs the publisher of `samples/networking/mqtt_publisher` against a small TLS broker on the host: one message over TLS 1.2 and 1.3, a certificate of another CA or for another name, a plaintext peer, and a broker that stays silent, refuses or closes. `scripts/test-mqtt-publisher.sh [all|native|target]` runs it, and `target` cross-builds the EVKB image. It needs the `mbedtls` and `tf-psa-crypto` projects. The PSA management job runs both. See the [sample](../samples/networking/mqtt_publisher/README.md).

## Management composition on `native_sim`

| Directory | What it runs |
| --- | --- |
| `tests/management_providers` | Host `ManagementProviders.*`: the event providers, status sources and the Access clock, each against a controlled answer |
| `tests/psa_ports` | The PSA providers' cases on Host and `native_sim`; `tests/psa_ports/suites` runs the Access and credential suites on them with `-DCRUX_TEST_SUITES_ON_PSA=ON` |
| `tests/native/tls_offload_probe` | A TLS socket over the native socket offload with a client on the host |
| `tests/native/management_composition` | The services together on real providers |
| `tests/native/management_services` | Every other management service on the same providers behind HTTPS, driven over TLS by `driver.py`; see [every management service on `native_sim`](../docs/native-management-services.md) |
| `tests/native/management_services/e2e`, `tests/web/project_sample` | The built Preact or Angular example packaged into the same image, and the small example project on Host; see [the web examples end to end](../docs/web-e2e-native.md) |
| `tests/native/management_ssh` | The services image with the wolfSSH provider beside the HTTPS listener, driven by OpenSSH and curl; see [the integrated image](../docs/ssh-integrated-image.md) |

`scripts/test-tls-offload-probe.sh [all|mbed|wolf]` and `scripts/test-native-composition.sh [host|mbed|wolf|target-mbed|target-wolf|all]` run them; `e2e-mbed` and `e2e-wolf` run `server_checks.py` and the browser cases of `web/e2e`. `mbed` needs the `mbedtls` and `tf-psa-crypto` projects, and the `psa-crypto` workflow runs it. `wolf` needs the `crux-secure-management` group and runs locally. `mbed` and `wolf` also build the services image and check it with `scripts/check-composition-image.py --services`. `target-*` only compiles. `scripts/test-ssh-integrated.sh [guards|build|controls|run|all]` builds and drives the SSH image and needs the same group. See the [composition](../docs/native-management-composition.md).

## Sample, image and entropy checks

Each runner below is build only or runs on `native_sim`; none operates a board.

| Runner | What it checks | CI |
| --- | --- | --- |
| `scripts/test-hello-crux.sh [--host\|--zephyr]` | Builds and runs the starter samples (`samples/hello_crux`, and on Zephyr `samples/file/basic` too) and checks their output | The script is not in the checks list |
| `scripts/test-rtt-development.sh` | Cross-builds the [RTT development images](../docs/rtt-development-console.md) and checks the release rule; it adds the `crux-rtt` group to the workspace | Zephyr CI, `io` shard |
| `scripts/test-management-mbed-rt1060.sh [static\|build\|all]` | Cross-builds and inspects the [Mbed TLS management image](../docs/rt1060-mbed-management-image.md) for the RT1060-EVKB | `build` in the `psa-management` job |
| `scripts/test-isn-fail-closed.sh [unpatched\|patched\|all]` | The [TCP initial sequence number with a failed random read](../docs/rt1060-isn-fail-closed.md) on `native_sim`; needs `mbedtls` and `tf-psa-crypto` | Not in the checks list |
| `scripts/test-wolf-entropy.sh [build\|run\|all]` | The [Wolf random source with a failing entropy device](../docs/rt1060-wolf-entropy.md) on `native_sim`; needs `crux-secure-management` | No default workflow |

## Test-only scenarios and board test images

A scenario that only a test compiles lives with that test, not under `samples/`:

| Folder | What compiles and runs it |
| --- | --- |
| `tests/system_consumer/scenario/` | A system-health scenario, compiled by `tests/system_consumer`, which `scripts/test-system.sh` runs |
| `tests/configuration/consumer_scenario.c` | A consumer configuration scenario, compiled by the Host test `tests/configuration`, which `scripts/check-host.sh` runs |
| `tests/messaging_consumer/scenario/` | A bounded periodic timing scenario, built and run by `scripts/test-messaging.sh` through `tests/messaging_consumer` |
| `tests/logging_consumer/scenario/`, `tests/serial_consumer/scenario/` | Compiled by `tests/logging_consumer` and `tests/serial_consumer`, which `scripts/test-logging.sh` and `scripts/test-serial.sh` run; `scripts/check-native-interfaces.py` checks their includes |
| `tests/web/project_sample/project/` | A project's own page and API route beside the management routes. The Host test `tests/web/project_sample` (CTest `Web.project_sample`, run by `scripts/check-host.sh`) compiles it, and `tests/build/test_project_sample.py` checks it |
| `tests/zephyr/framework_crash_dump_link/` | The framework as Zephyr's core dump backend ([crash record](../docs/framework/crash-dump.md)), linked for the RT1060-EVKB by the CI check `crash-dump-board-build`, because Zephyr has no core dump on `native_sim`. Never flashed or run |

Probe, power-cut and Flash safety images test a board or a procedure.
They teach no single thing, so they live under `tests/board_images/`, not under `samples/`:

| Folder | Twister ids |
| --- | --- |
| [`tests/board_images/sd_card_power_cut_append/`](board_images/sd_card_power_cut_append/README.md) | `crux.file.sd_card_power_cut_append` and `.test` |
| [`tests/board_images/sd_card_power_cut_replace/`](board_images/sd_card_power_cut_replace/README.md) | `crux.file.sd_card_power_cut_replace` and `.test` |
| [`tests/board_images/sd_card_probe/`](board_images/sd_card_probe/README.md) | `crux.file.sd_card_probe` and `.stack`, `.removal` |
| [`tests/board_images/sd_card_power_cut_sequence/`](board_images/sd_card_power_cut_sequence/README.md) | `crux.file.sd_card_power_cut_sequence` and `.start`, `.append`, `.replace`, `.format`, `.native`, `.native.start`, `.native.append`, `.native.replace`, `.native.format` |
| [`tests/board_images/flash_safety_check/`](board_images/flash_safety_check/README.md) | none: `scripts/test-flash-safety-check.sh` builds and inspects it and never programs it |
| [`tests/board_images/integration_probe/`](board_images/integration_probe/README.md) | The EVKB device, network and integrated images; see its README |
| [`tests/board_images/base_measurement/`](board_images/base_measurement/README.md) | none: a measurement build of the base image (stack, heap and start time), built by hand; `tests/build/test_base_measurement.py` checks its files |
| [`tests/board_images/network_settings/`](board_images/network_settings/README.md) | none: the base image with its volume on the microSD card, so that saved network settings survive a reset, built by hand; `tests/build/test_network_settings_image.py` checks its files |
| [`tests/board_images/framework_update/`](board_images/framework_update/README.md) | none: the base image with the update commands; `scripts/framework/check-update-image.sh board` builds it and never programs it |

## Test coverage

The [`coverage.yml`](../.github/workflows/coverage.yml) workflow measures how many lines and branches of Core (`components/`) and of the framework (`framework/src/`) the tests execute. Nothing is uploaded outside GitHub and no badge exists. `ci.yml` calls it ([Coverage](../docs/ci.md#selection-rules)): the Host part runs on every ready pull request and merge that changes more than documentation, on a draft whose fast run falls back to the full tier or that changes the framework's host-tested sources, and nightly; the `native_sim` part runs nightly. Both run when you start the workflow by hand (`workflow_dispatch`, tier `nightly`).

**The coverage gate.** `scripts/coverage-host.sh gate` is the one coverage threshold of the repository ([ADR-0009 T12](../docs/decisions/0009-tiered-ci.md#t12-one-host-coverage-gate)). It fails when the Host line total of Core or of the framework is below 96 percent, or when either was not measured. 96 is Core's measured floor: the lowest Host line total on `main` from 2 to 4 December 2026 was 96.47 percent, rounded down. The framework's own gate was also 96 before, over the same `framework/src/` sources, but measured with GCC and gcov; this job measures it with Clang 18 and `llvm-cov gcov`, which reads higher (97.1 percent, 1039 of 1070 lines, with GCC; 98.0 percent, 1126 of 1149 lines, with Clang). Each area must pass on its own, so Core's larger total cannot hide a framework drop. The per-component rows have no threshold. Raise the floor with an approved change; never lower it to make a check pass. `native_sim` coverage has no threshold.

| Part | Script | What runs |
| --- | --- | --- |
| Host | `scripts/coverage-host.sh run`, `report`, then `gate` | The root CMake tree with `--coverage` added (the `host-debug` settings otherwise) and its CTest set, and the framework host tests (`tests/framework/host`, option `CRUX_HOST_COVERAGE`), both built with Clang 18 and read with `llvm-cov gcov` through gcovr |
| `native_sim` | `scripts/coverage-native-sim.sh run` then `report` | The Time, Logging, System and FatFs File Twister suites on `native_sim/native/64`, through gcovr |

The instrumented Host run skips `Ssh.cli_entry_symbols` by name, because `--coverage` adds `llvm_gcda_*` and `llvm_gcov_init` references that the test rejects; it runs in the normal Host job. Each job writes a per-component table to the run summary and uploads an HTML report, `coverage.json`, a text report and `summary.md` as an artifact. `scripts/coverage-summary.py` builds the table and checks the gate; `tests/build/test_coverage_summary.py`, `tests/build/test_coverage_workflow.py` and `tests/framework/tooling/test_host_coverage_gate.py` test it and the wiring. To run the report step locally, install gcovr 8.3 by hand; the Dev Container has `llvm-cov-18` but not gcovr. The Jenkins pipeline runs the Host part on every build ([Jenkins stages](../docs/ci.md#stages)). A build, test or gate failure fails the job, and on GitHub `ci-gate`; a report-step tool failure only leaves a warning, and the gate then fails because nothing was measured. Jenkins runs the gate in the blocking `coverage-host` stage of Build and Test ([Jenkins stages](../docs/ci.md#stages)).

A Host test that ends a forked child without exit handlers calls `crux_test_child_exit()` from [`support/child_exit/child_exit.h`](support/child_exit/child_exit.h), not `_exit()`, so that the coverage counts of that case are written. A child that ends by a signal, such as an expected abort, still records no counts.

Not measured: hardware runs, the Python and shell checks, suites outside the list above, consumer suites that `host.yml` builds in separate trees, test sources, and Zephyr, kernel, vendor and fetched library code. The figures show which code the tests execute, not whether the tests check it.
