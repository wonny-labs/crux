# Running the tests

This guide is for anyone who changes Crux: which checks to run before a pull request, how to run one test while you work, and how the Zephyr scripts pick a board. The [test suites reference](suites.md) lists every suite, its runner and what it proves.

No suite operates hardware, except the physical suites under `target/` (`scripts/test-target.sh` and the `capture_probe*.py` runners), which reset a flashed EVKB through J-Link and need a separately authorised hardware run. A Linux, `native_sim` or simulator result is not board evidence, and a cross-build shows only that an image links. Other physical runs go through the [device-control tool](../tools/device_control/README.md).

## Before you open a pull request

Run these in the Dev Container, from the repository root. Choose the ones that fit the change.

| Change | Command |
| --- | --- |
| Any code change | `scripts/check-host.sh` |
| Any code change, memory and undefined behaviour | `CRUX_HOST_PRESET=host-sanitize scripts/check-host.sh` |
| Any code change | `scripts/check-format.sh` |
| Any code change | `scripts/analyze-host.sh` |
| Any code change | `scripts/check-dependencies.sh` |
| Framework (`framework/`, `tests/framework/`, `scripts/framework/`) | [Framework tutorial, Part A](../docs/framework/tutorial.md#part-a-host-tests) for the host tests, tooling tests and boundary check; [the `native_sim` scenarios](../docs/framework/tutorial.md#part-b-the-native_sim-scenarios) |
| Documentation | `python3 scripts/check_docs.py` (Python 3.11 or later; the first run needs `python3 scripts/check_docs.py --install` for the pinned link checker), `python3 -m unittest discover -s tests/docs`, and the page checks in `tests/build` that [Documentation guidelines, Checks](../docs/documentation-guidelines.md#checks) lists |
| Zephyr changes | `scripts/check-zephyr-smoke.sh`, and the `scripts/test-<component>.sh` of the component you changed (see the [test suites reference](suites.md)) |

`scripts/check-host.sh` works without network access, so it needs GoogleTest fetched once: the Dev Container's set-up does that, and elsewhere one run of `scripts/bootstrap-host.sh`. Full Zephyr suites are slow in a container with few processors ([Disk and memory](../docs/getting-started.md#5-disk-and-memory)). CI runs most of these checks; [`scripts/ci/checks.toml`](../scripts/ci/checks.toml) lists them and [Continuous integration](../docs/ci.md) says which tier runs each. Some runners named in [Component readiness](../docs/component-readiness.md) run locally only. On GitHub, push the branch to a draft pull request to see the fast tier's results, and mark it ready for the full tier. On Jenkins, a change request build runs the full tier, and a draft may not get one ([Drafts on Jenkins](../docs/ci.md#drafts-on-jenkins)). Record the checks in the pull request as [Pull requests and review](../CONTRIBUTING.md#pull-requests-and-review) says, including the ones you did not run.

## Run one test

Run these from the repository root in the Dev Container, after one full run of the check that builds the tests.

| What | Command |
| --- | --- |
| Linux CTest tests whose name matches a regular expression | `ctest --preset host-debug -R '^Reboot\.'` (after `scripts/check-host.sh`, or `cmake --build --preset host-debug`) |
| The same under the sanitizers | `ctest --preset host-sanitize -R '^Reboot\.'` (after `CRUX_HOST_PRESET=host-sanitize scripts/check-host.sh`) |
| One Python test file | `python3 -m unittest discover -s tests/build -p test_version.py` |
| One Python test method | `python3 -m unittest discover -s tests/build -p test_version.py -k test_name_or_part` |
| One framework tooling test file | `python3 -m unittest discover -s tests/framework/tooling -p test_boundary.py` |
| One Twister test on `native_sim` | `repo=$(pwd); (cd .. && west twister -p native_sim/native/64 -T "$repo/tests/i2c_zephyr")` |
| One framework check of the CI map | `scripts/ci/run-tier.sh full --job framework-base --check base-config` |

CTest names are set by `add_test(NAME ...)` in each `tests/*/CMakeLists.txt`; `ctest --preset host-debug -N` lists them. The Twister command runs from the west workspace folder, the parent of the clone, as the `scripts/test-*.sh` scripts do; each of those scripts states its own Twister arguments.

## Keep assert() live in host tests

Every host test target keeps `assert()` live in Release builds: add `-UNDEBUG` to its `target_compile_options`. A Release build passes `-DNDEBUG`, and `assert()` does nothing when `NDEBUG` is defined where `<assert.h>` is included ([cppreference, `assert`](https://en.cppreference.com/w/c/error/assert)). GCC and Clang process `-D` and `-U` in command-line order ([GCC, Preprocessor Options](https://gcc.gnu.org/onlinedocs/gcc/Preprocessor-Options.html)), and CMake puts target options after the build-type flags, so `-UNDEBUG` wins.

`scripts/check-assert-live.py` checks the rule on the compile databases it is given ([`CMAKE_EXPORT_COMPILE_COMMANDS`](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html)), Debug or Release. It fails, naming the file and the target, when a source under `tests/` reaches `<assert.h>` or `<cassert>`, directly or through a quoted header inside the repository, and `-UNDEBUG` is not its last `NDEBUG` option. It checks all given databases together; at least one of them must compile such a source. `TestSupport.assert_live` shows that `-UNDEBUG` keeps a false assertion aborting.

`scripts/check-host.sh` runs the check on the database of its preset build (`build/linux/debug` or `build/linux/sanitize`). That build does not contain `tests/logging_consumer`, `tests/serial_consumer` and `tests/system_consumer`: `scripts/test-logging.sh`, `test-serial.sh` and `test-system.sh` build them separately, each into `build/<name>-consumer`, with its own compile database (the projects set `CMAKE_EXPORT_COMPILE_COMMANDS`). Each of those scripts runs the check on its own database after `ctest`, with or without `--host-only`. The other consumer builds have no source that reaches `<assert.h>`, so the check does not apply to them. To check all four databases in one run without the scripts, configure the consumers and pass the databases together:

```sh
for name in logging serial system; do
    cmake -S tests/${name}_consumer -B build/${name}-consumer -G Ninja
done
python3 scripts/check-assert-live.py build/linux/debug/compile_commands.json \
    build/logging-consumer/compile_commands.json build/serial-consumer/compile_commands.json \
    build/system-consumer/compile_commands.json
```

The builds under `tests/native/` are outside this rule and this check, because they are not host CMake builds: some are Zephyr `native_sim` probes, and the others are compiled by their Python drivers with their own `cc` command.

## Board input

The Zephyr scripts take the board from `CRUX_BOARD_TARGET`, a `west build -b` board target such as `mimxrt1060_evk@B//qspi`. It does for these scripts what west's `build.board` option does for `west build` ([Setting a Default Board](https://docs.zephyrproject.org/latest/develop/west/build-flash-debug.html#setting-a-default-board)). Unset, each script builds the board it always built. `scripts/lib/board.sh` holds the rules.

| Scripts | Board |
| --- | --- |
| `test-time-periodic.sh`, `test-time-busy-wait.sh`, `test-execution.sh`, `test-portable-execution.sh`, `test-integrated-smoke.sh`, `test-serial.sh`, `test-logging.sh`, `test-system.sh`; `test-zephyr-time.sh`, which also takes it as its argument | `CRUX_BOARD_TARGET`, default `mimxrt1060_evk@B//qspi`. The application decides whether it supports the board: one without an overlay for it fails at configuration. These scripts list the NXP HAL modules, so a board of another vendor also needs its HAL module added |
| `check-zephyr-smoke.sh` | `CRUX_BOARD_TARGET`; without it the board build is skipped |
| `build-target.sh`, `test-product-template.sh` | Their argument (CI passes `CRUX_BOARD_TARGET`) |
| `build-debug-target.sh` | Its argument, else `CRUX_BOARD_TARGET`, else `west config build.board`, else `mimxrt1060_evk@B//qspi` |
| `test-integration-probe-rt1170.sh` | RT1170-EVK Rev A CM7 only |
| `test-networking.sh`, `test-networking-physical.sh`, `test-integration-probe.sh`, `test-flash-safety-check.sh`, `test-boot-composition.sh`, `test-file-rt1060-compile.sh`, `test-file-emmc-compile.sh`, `test-storage-emmc.sh`, `test-management-mbed-rt1060.sh`, and the target modes of `test-web.sh`, `test-psa-crypto.sh`, `test-native-composition.sh`, `test-ssh-provider.sh`, `test-ssh-wolf-settings.sh` and `test-ssh-sftp-compile.sh` | RT1060-EVKB Rev B only |
| VS Code **Board:** and **Framework image:** tasks and profiles | `west config build.board` through `build-debug-target.sh` and `scripts/framework/build-board.sh`, default the RT1060-EVKB Rev B; the profiles take the J-Link device from the build ([build guide](../docs/build.md#native_sim-and-the-board-in-vs-code)) |
| `test-gpio.sh`, `test-i2c.sh`, `test-spi.sh` | Every board with an overlay in the test; `CRUX_BOARD_TARGET` is not read |

A one-board script given another board stops with one line before it builds. The board-generic scripts build in `build/zephyr/<purpose>-<board>`, as west's `build.dir-fmt` names folders after `{board}` ([west configuration](https://docs.zephyrproject.org/latest/develop/west/build-flash-debug.html#configuration-options)). `<board>` is `evkb` for the RT1060-EVKB Rev B and `rt1170` for the RT1170-EVK Rev A CM7, the names these folders already had, and for any other board its full target with every run of other characters replaced by `_`, such as `mimxrt1180_evk_mimxrt1189_cm33` for `mimxrt1180_evk/mimxrt1189/cm33` or `mimxrt1180_evk//cm33`. A board with more than one core needs the core in the target, as `west build` does. `build-target.sh` and `build-debug-target.sh` use `build/zephyr/<board target with _>`.

## Physical UART: `target/`

`scripts/test-target.sh` runs a pytest suite on macOS against the already flashed EVKB QSPI sample, and exits on any other system. It never flashes. Its fixture validates the ELF against a provenance manifest and requires a retained GDB download and section-comparison log for that image. Stop VS Code debugging, J-Link GDB Server and all serial monitors first. The suite supports only the verified EVKB QSPI setup. Create the venv with Python 3.10 or later, because the pinned pytest needs it; the `/usr/bin/python3` of macOS is Python 3.9.

```sh
python3 -m venv build/tools/m4-venv
build/tools/m4-venv/bin/python -m pip install -r tests/target/requirements.txt
scripts/test-target.sh \
  --uart <serial device> \
  --elf <verified-zephyr.elf> --manifest <matching-provenance.json> \
  --flash-log <gdb-download-and-compare.log> \
  --probe <J-Link serial> --board 'mimxrt1060_evk@B//qspi' \
  --evidence build/evidence/m4/<new-run-directory> \
  -v --junitxml=build/evidence/m4/<new-run>.junit.xml
```

The evidence directory must be new, so failed evidence is not overwritten. A run retains the raw and timestamped bytes, the transaction results, the firmware and source identity, and the reset output. The retained `reset.jlink` script only resets, starts and disconnects, and the final reset leaves the sample running at a fixed test date, not the development machine's clock.

## Where each suite is described

The [test suites reference](suites.md) has a section for each area, with its script, what it checks and its limits.
