# Tutorial: your first build and run

Purpose: take a working Dev Container to a first run of the framework's host tests, its `native_sim` scenarios and
a board image. Each step gives the command and what you should see.

## Prerequisites and the Dev Container

Finish [Getting started](getting-started.md#set-up-the-dev-container) first. The framework uses Crux's Dev Container,
the same one as Crux's [Tutorial](../tutorial.md), with its `zephyr` step done. If your network's proxy re-signs TLS
(the symptom is in [Getting started](getting-started.md#prerequisites)), put your organisation's root CA
(PEM or DER, as a `.crt`, `.pem` or `.cer` file) in `.devcontainer/certs/` before the container is built; the
[folder README](../../.devcontainer/certs/README.md) gives the steps.

Run each command of this page in a terminal of the Dev Container, from the repository root (`/workspace/crux`).

## Part A. Host tests

### 1. Host tests

Plain C tests of the portable code, with no Zephyr:

```bash
cmake -S tests/framework/host -B build/host -G Ninja -DWORKLOAD_SANITIZE=OFF && cmake --build build/host && ctest --test-dir build/host --output-on-failure
```

A pass ends with `100% tests passed`. CI also runs them with the sanitizers on, in another build folder:

```bash
cmake -S tests/framework/host -B build/host-asan -G Ninja -DWORKLOAD_SANITIZE=ON && cmake --build build/host-asan && ctest --test-dir build/host-asan --output-on-failure
```

[Run the host tests](native-setup.md#run-the-host-tests) has the details.

### 2. Tooling tests and the boundary check

The tooling tests read the repository's scripts, workflows, build files and documents. The boundary check
checks the include rules of the source trees against the Crux headers of the clone:

```bash
python -m unittest discover -s tests/framework/tooling
python scripts/framework/check_boundary.py --crux-root .
```

The tests end with `Ran <n> tests in <t>s` and `OK` (or `OK (skipped=<m>)`), and the check prints
`boundary check passed`. The other checks of CI (format, static analysis, SPDX) run the same way, for example
`bash scripts/framework/check-format.sh`; [CONTRIBUTING.md](contributing.md#build-and-test) lists the jobs.

## Part B. The `native_sim` scenarios

### 3. Switch the workspace to the framework's manifest

The Dev Container's west workspace follows Crux's `west.yml`. The framework's scenarios need its manifest,
`scripts/framework/ci/west-framework.yml`, which imports `west.yml` and adds `picolibc` without the wolf projects
([dependencies.md](dependencies.md)). Switch to it once per workspace:

```bash
west config manifest.file scripts/framework/ci/west-framework.yml && west update
```

`west update` ends without an error, and `modules/lib/picolibc` exists in the workspace folder. The switch changes
only the workspace's `.west/config`, not a file of the repository, and `scripts/bootstrap.sh` keeps working after
it. To go back to Crux's manifest, run `west config manifest.file west.yml`; `modules/lib/picolibc` stays in the
workspace folder, unused, until you remove it, and a `west update` brings the projects to Crux's pins. After a
`git pull` that changes `west.yml` or `scripts/framework/ci/west-framework.yml`, run `west update` again.

Do not run `west init` here: the parent folder of the clone is already the west workspace.

### 4. Fetch the Mbed TLS modules

The base image and its scenarios use the Mbed TLS profile of Crux, so the workspace needs the Mbed TLS modules.
They are in the optional group `crux-secure-management`, which is off in `west.yml`. These commands are those of
the `base` job of CI: they check that switching the group on would fetch only the Mbed TLS modules, switch it on
in the workspace and fetch them. Run them once per workspace:

```bash
mkdir -p build && west list --all -f "{name} {active}" > build/list-default.txt && python scripts/framework/check_mbed_only.py --crux-is-manifest --mode default < build/list-default.txt && west config --local manifest.group-filter -- +crux-secure-management && west list --all -f "{name} {active}" > build/list-mbed.txt && python scripts/framework/check_mbed_only.py --crux-is-manifest --mode mbed --baseline build/list-default.txt < build/list-mbed.txt && west update
```

It ends without an error, and `modules/crypto/mbedtls` and `modules/crypto/tf-psa-crypto` exist in the workspace
folder. If a check fails, it prints the project that would be fetched and nothing is fetched.

### 5. One `native_sim` run

`native_sim` is a simulated Zephyr board that runs as an ordinary program on the host. Twister, Zephyr's test
runner, builds and runs every scenario of the base image in `tests/framework`, as the `base` job does:

```bash
west twister -p native_sim/native/64 -T tests/framework --exclude-tag product --inline-logs --clobber-output -O twister-out-base
```

It ends like this (the end of each line cut):

```text
INFO    - 11 of 11 executed test configurations passed (100.00%), 0 built (not run), 0 ...
INFO    - 38 of 38 executed test cases passed (100.00%) on 1 out of total ... platforms ...
```

All 11 Twister ids of the [scenario table](native-setup.md#run-the-base-image-scenarios) must be there and
passed. A lower count means that a scenario did not run.

`-T tests/framework` is relative to the repository root. Twister writes its output to `twister-out-base` there, with
a build folder for each scenario, and `--inline-logs` prints the output of a failed scenario. The host tests build
under `build/`, which `.gitignore` excludes. It does not exclude `twister-out-base`: do not commit that folder.

## Part C. Run on your board

Building needs no board. Running an image on one needs the owner's authorisation
([glossary](glossary.md#people-and-board-procedures)); see the [board route](board-bring-up.md),
the [supported boards](repository-readme.md#supported-boards) and
[what has run on a board](roadmap.md#what-has-run-on-a-board).

### 6. Build the base image for the RT1060-EVKB

This is the cross-build of the base image that the `base` job of CI runs. It needs the Mbed TLS modules of step 4:

```bash
west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/base tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON "-DEXTRA_CONF_FILE=conf/base.conf" "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay"
```

The image is `build/base/zephyr/zephyr.bin`, next to `zephyr.meta`.

### 7. Flash and debug the board

[Board bring-up](board-bring-up.md) connects the probe, links the Crux board page for flash and debug, and adds
this repository's image, its VS Code tasks and debug profiles and the network and console values of the base image.

## Next steps

- Make a first change, from a branch to a pull request: [first-change.md](first-change.md).
- Look up a failure by its message: [troubleshooting.md](troubleshooting.md).
- Pick the next page from the [README](repository-readme.md#where-to-read-next).
