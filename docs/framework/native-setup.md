# Set up without the Dev Container

This how-to sets up the native route: the tools of the CI image installed on an Ubuntu 24.04 x86_64 host, with no
Docker. Then it fetches the Mbed TLS modules, runs the `native_sim` scenarios of the base image, builds the base image
for the board, and runs the host tests, the tooling tests and the boundary check with the commands of the CI jobs.

## What you need first

The native route needs Ubuntu 24.04 on x86_64 and Python 3.12. On Windows use WSL2 with an Ubuntu
24.04 distribution and work in the Linux file system (your home directory), not under `/mnt/c`: the builds are slow
there and file modes can differ. Clone with `git clone -c core.autocrlf=false` if your Git for Windows settings
could reach the clone, because CRLF line ends break the shell scripts (see
[troubleshooting.md](troubleshooting.md)). CI runs on x86_64 only.

- A west workspace. The repository is the west manifest repository. Its framework manifest,
  `scripts/ci/west-framework.yml`, imports the repository's own `west.yml` (a self import), which brings
  Zephyr and the Zephyr modules, and adds the test-only project `picolibc`, which the `native_sim` scenarios in
  `tests/framework` select. [dependencies.md](dependencies.md) explains the manifest.
- The Mbed TLS modules of the optional group `crux-secure-management`, which the base image and its scenarios
  need. The group is off in `west.yml`; [Fetch the Mbed TLS modules](#fetch-the-mbed-tls-modules) switches it
  on in your workspace.
- The Python packages of Zephyr's base, build-test and run-test requirements, `west` 1.5.0, CMake 3.28.4 and
  Ninja 1.11.1 (the versions that the `base` job installs), in one virtual environment for the workspace.
- A host toolchain and the host packages that the `base` job installs, plus `python3-venv`, which the job does
  not need because `actions/setup-python` provides Python. Ubuntu 24.04 refuses `pip install` into the system
  Python (PEP 668), so do not skip the virtual environment.
- The Zephyr SDK 1.0.1 with the `arm-zephyr-eabi` toolchain, which the `base` job installs before it runs
  Twister. It is needed for the board build. Whether a `native_sim` run alone needs it was not tested;
  install it anyway, as CI does.
- Free disk space for Zephyr, its modules and the SDK. Nothing in the repository states a size.

The workspace directory holds the clone, the `.west` directory, `zephyr/`, `modules/` and the virtual
environment. The clone must be named `crux`, because `west.yml` sets `self: path: crux`
and a test pins it. Do not clone into your home directory itself: `west init -l` would put `.west`, `zephyr/`
and `modules/` there.

```bash
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential gcc-multilib ca-certificates device-tree-compiler file gperf git \
  libmagic1 libsdl2-dev pkg-config python3-dev python3-venv wget xz-utils
```

`gcc-multilib` is in the CI list, and CI runs on x86_64 only. The package does not exist on arm64 hosts, and
whether `native_sim/native/64` builds and runs on an arm64 host was not checked.

```bash
mkdir -p ~/crux-ws && cd ~/crux-ws
git clone https://github.com/wonny-labs/crux.git crux
python3 -m venv .venv && . .venv/bin/activate
python -m pip install cmake==3.28.4 ninja==1.11.1 west==1.5.0
west init -l --mf scripts/ci/west-framework.yml crux
west update
python -m pip install -r zephyr/scripts/requirements-base.txt \
  -r zephyr/scripts/requirements-build-test.txt \
  -r zephyr/scripts/requirements-run-test.txt \
  -c crux/scripts/requirements-constraints.txt
```

`west update` fetches Zephyr and its modules from GitHub. It fetches nothing for Crux: the clone is the manifest
repository.
It takes a while and uses a lot of disk.

The SDK step. CI runs it from the `zephyr` directory, with the version and the install base taken from the
workflow's variables, and passes the workflow's token. Locally the values are concrete, and the token is not
needed (it only avoids GitHub's rate limit for anonymous requests; add `--personal-access-token` with your own
token if you hit it):

```bash
cd zephyr
west sdk install --version 1.0.1 --install-base "$HOME" --gnu-toolchains arm-zephyr-eabi
cd ..
export ZEPHYR_SDK_INSTALL_DIR="$HOME/zephyr-sdk-1.0.1"
export ZEPHYR_BASE="$PWD/zephyr"
```

The two `export` lines mirror the `env` of the CI steps. Every later command on this page runs from
`~/crux-ws` with the virtual environment active (`. .venv/bin/activate`) and, for Twister and the board build,
with these two variables set, unless a section says to use the repository root. Paths such as
`crux/tests/framework` are relative to `~/crux-ws`.

## Fetch the Mbed TLS modules

The base image and its scenarios use the Mbed TLS profile of Crux. The modules are in the optional group
`crux-secure-management`, which is off in `west.yml` because the same group of the Crux manifest also holds GPL and
commercial stacks. The `base` job switches the group on in its own runner, after `scripts/framework/check_mbed_only.py` has
checked that only the Mbed TLS modules would be fetched. Run the same steps (the checks `base-mbed-default`,
`base-mbed-group-on` and `base-mbed-fetch` in `scripts/ci/checks.toml`) once in your workspace:

```bash
west list --all -f '{name} {active}' > list-default.txt
python crux/scripts/framework/check_mbed_only.py --crux-is-manifest --mode default < list-default.txt
west config --local manifest.group-filter -- +crux-secure-management
west list --all -f '{name} {active}' > list-mbed.txt
python crux/scripts/framework/check_mbed_only.py --crux-is-manifest --mode mbed --baseline list-default.txt < list-mbed.txt
west update
for name in wolfssl wolfssh wolfpsa; do test ! -e "modules/crypto/$name" || echo "unexpected $name"; done
for name in mbedtls tf-psa-crypto; do test -d "modules/crypto/$name" || echo "missing $name"; done
```

The checks before `west update` stop the run if the group would fetch anything beyond the Mbed TLS modules. The two
`for` loops are CI's check after the fetch (CI exits on a finding; here they print a line): no wolf project may be on
disk and both Mbed modules must be. Mbed TLS and TF-PSA-Crypto are distributed as Apache-2.0 OR GPL-2.0-or-later.
The group stays on in this workspace; `west config --local -d manifest.group-filter` puts the workspace back to the
default filter, and the fetched modules stay on disk.

## Run the base image scenarios

One command runs every scenario of the base image, because it points Twister at the whole `tests/framework`
directory. It is the command of the check `base-native-sim`. The application template's own first test is outside `tests/framework`; the template job runs it in the copy's workspace:

```bash
west twister -p native_sim/native/64 -T crux/tests/framework \
  --inline-logs --clobber-output -O twister-out-base
```

To run one scenario, point `-T` at its directory, for example `crux/tests/framework/base`. This is
ordinary Twister usage and was not run for this page.

A pass ends with lines like these, in the form of the log of the `base` job of the `ci` run:

```text
INFO    - 48 of 48 executed test configurations passed (100.00%), 0 built (not run), 0 ...
INFO    - 132 of 132 executed test cases passed (100.00%) on 1 out of total ... platforms ...
```

Counts change when a scenario is added, so read them as an example. All 48 Twister ids of the table below must be
present and passed; a lower count means that a scenario did not run. The scenario `interactive` runs a pytest file,
which needs the run-test requirements installed above.

| Directory | Twister ids |
|---|---|
| `base` | `crux.framework.native_sim.base` |
| `application` | `crux.framework.native_sim.application`, `crux.framework.native_sim.commands`, `crux.framework.native_sim.alarm_reset` |
| `application_held` | `crux.framework.native_sim.application_held` |
| `crash_files` | `crux.framework.native_sim.crash_files` |
| `factory_reset_boot_data` | `crux.framework.native_sim.factory_reset_boot_data` |
| `fatal_reset` | `crux.framework.native_sim.fatal_reset` |
| `identity_required` | `crux.framework.native_sim.identity_required`, `.identity_required.store_unusable`, `.identity_required.certificate_unread` |
| `interactive` | `crux.framework.native_sim.interactive` |
| `link_down` | `crux.framework.native_sim.link_down` |
| `log_file` | `crux.framework.native_sim.log_file` |
| `management_listener` | `crux.framework.native_sim.management_listener` |
| `network_dhcp` | `crux.framework.native_sim.network_dhcp` |
| `network_flood` | `crux.framework.native_sim.network_flood`, `.network_flood.receive_limit` |
| `network_second` | `crux.framework.native_sim.network_second` |
| `network_settings` | `crux.framework.native_sim.network_settings`, `.network_settings.dhcp`, `.network_settings.disk`, `.network_settings.second`, `.network_settings.no_storage` |
| `no_watchdog` | `crux.framework.native_sim.no_watchdog` |
| `persistent_volume` | `crux.framework.native_sim.persistent_volume.power_cut`, `.blank`, `.damaged`, `.unreadable`, `.prepare`, `.log_power_cut`, `.log_small`, `.log_blank` |
| `recovery` | `crux.framework.native_sim.recovery` |
| `reset_input` | `crux.framework.native_sim.reset_input`, `.reset_input.prepare` |
| `roles` | `crux.framework.native_sim.roles.product`, `.administrator`, `.invalid`, `.refused_by_access`, `.template` |
| `serial_only` | `crux.framework.native_sim.serial_only`, `.serial_only.file_area`, `.serial_only.status_refused` |
| `storage` | `crux.framework.native_sim.storage` |
| `storage_port` | `crux.framework.native_sim.storage_port.no_format`, `.store_root_refused` |
| `time_sync` | `crux.framework.native_sim.time_sync` |

The scenario `update` needs MCUboot and has no Twister entry. `scripts/framework/check-update-image.sh native-sim`,
the command of the check `update-image-native-sim`, fetches MCUboot, builds the scenario and runs it.

The scenarios of a volume on Reliance Edge are in `tests/native/framework_reliance_volume` and run from
`scripts/test-storage-emmc.sh` ([test suites](../../tests/suites.md#emmc-simulator-on-native_sim)), because
the framework's workspace does not fetch that file system.

What a scenario can and cannot show is stated in the header of its test source. The `base` job runs the command
above as one step and its later steps build for the board. Read the checks of a commit on GitHub for the real
outcome.

## Build the base image for the board

The command of the check `base-build`. It needs the SDK and the Mbed TLS modules above:

```bash
west build -p always -b 'mimxrt1060_evk@B//qspi' -d crux/build/base \
  crux/tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON \
  "-DEXTRA_CONF_FILE=conf/base.conf" \
  "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay"
```

The image is `crux/build/base/zephyr/zephyr.bin`, next to `zephyr.meta`. Building needs no board;
[board-bring-up.md](board-bring-up.md) runs the image on one.

## Run the host tests

These are plain C tests of the portable core of the framework, built with CMake on the build host.
They need no Zephyr. The `Host tests` job runs them twice, once with the sanitizers off and once on. The
commands, copied from the checks `host-tests-sanitize-off` and `host-tests-sanitize-on` of `scripts/ci/checks.toml`:

```bash
cmake -S tests/framework/host -B build/host -G Ninja -DWORKLOAD_SANITIZE=OFF
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

```bash
cmake -S tests/framework/host -B build/host-asan -G Ninja -DWORKLOAD_SANITIZE=ON
cmake --build build/host-asan
ctest --test-dir build/host-asan --output-on-failure
```

Use a different build directory for the second run (for example `build/host-asan`) so that it does not reuse the
first one; CI starts each matrix leg on a fresh runner. These commands run from the repository root
(`~/crux-ws/crux`; the `Host tests` job checks the repository out without a separate path). They need
CMake 3.20 or newer, Ninja and a C compiler; the virtual environment above provides the first two.

The host tests are the programs `tests/framework/host/test_*.c`: `time_sync_policy`, `time_sync`, `startup`, `management_policy`, `product_roles`,
`root_clear`, `boot_record`, `recovery`, `recovery_early`, `fatal_handler` (two tests), `retained_zephyr`, `supervision`, `device_state`, `reboot_policy`, `app_contract`, `app_requests`,
`app_restart`, `app_commands`, `cli_modules`, `cli_start` (three tests), `file_area_start` (50 tests), `network_settings_start`, `network_second_start` (three tests), `storage_mount` (six tests), `storage_logs`, `log_file_start`, `log_file_commands`,
`update_start`, `update_interlock`, `update_trial`, `supervision_commands` (four tests),
`configuration_close` (twelve tests), `factory_reset`, `image_trial`, `service_alarm`, `alarm_reset`, `service_progress`, `crash_record`, `crash_dump`, `crash_store` (two tests), `crash_commands`, `reset_record`, `reset_hold`, `reset_erase`, `reset_input` and `reset_report`, and the three corpus runs of the fuzz targets, `crux_framework_fuzz_boot_record_corpus`,
`crux_framework_fuzz_crash_record_corpus` and `crux_framework_fuzz_management_text_corpus` (`tests/framework/host/CMakeLists.txt`). CTest lists these 123 and ends with
`100% tests passed, 0 tests failed out of 123`.

## Run the tooling tests and the boundary check

These are Python tests of the scripts, workflows, documents and build files, plus the include check.
The [framework checks](contributing.md#build-and-test) describe them as the checks that run locally. They need only PyYAML. From
the repository root, with the workspace virtual environment active (or a new one, as that page shows):

```bash
cd ~/crux-ws/crux
python -m pip install pyyaml
python -m unittest discover -s tests/framework/tooling -v
python scripts/framework/check_boundary.py
```

A pass ends the test run with `Ran <n> tests` and `OK`, and the check prints `boundary check passed`.

CI runs a stronger form of the boundary check, against the Crux headers of the clone, and a second
check from Crux. From the workspace directory:

```bash
cd ~/crux-ws
python crux/scripts/framework/check_boundary.py --repo crux --crux-root crux
cd crux
python scripts/framework/check_include_domains.py --checker "$PWD/templates/product/check_domain_includes.py"
```

Run from the wrong directory, `check_boundary.py` finds none of its trees and fails with status 2 and a message;
it does not print a pass. [composition-zone.md](composition-zone.md#running-the-check) explains both commands.

## If something fails

CI is the reference. The checks of a commit on GitHub show the same jobs that these commands come from. A
failure that appears only on your machine may be a difference in the host, the toolchain or the workspace.
[troubleshooting.md](troubleshooting.md) lists the failures that have a known cause, by their message, and says
how to read the CI logs; it does not cover every difference. Any change to the boundary lists, the
workflows or the other files that CONTRIBUTING.md and AGENTS.md treat as reviewed (a reading aid is in
[adding-a-capability.md](adding-a-capability.md#files-that-need-a-reviewed-change)) is a reviewed change under
[CONTRIBUTING.md](../../CONTRIBUTING.md), not a fix for a local failure.
