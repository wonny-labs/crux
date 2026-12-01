# Tutorial: your first build and run

This tutorial takes you from a working Dev Container to the host tests, the `native_sim` scenarios and a board
image of the base image. Each step gives the command and what you should see. Part A runs the host tests and the
checks, Part B runs the `native_sim` scenarios of the base image, and Part C builds the base image for a board and
points at the board route.

`base`: the controller image with every framework service and no application; the image that products build on and
testers run.

## Prerequisites and the Dev Container

Finish [Getting started](getting-started.md#set-up-the-dev-container) first: the clone in a folder named
`crux` under a parent folder of its own, and a first run of the Dev Container that ends with
`West version: v1.4.0`. If your network's proxy re-signs TLS (the symptom is in
[Getting started](getting-started.md#prerequisites)), put your organisation's root CA (PEM or DER, as a `.crt`, `.pem` or `.cer` file) in
`scripts/framework/pending/devcontainer/certs/` of the clone before the first **Dev Containers: Reopen in Container** or
`bash scripts/framework/dev-shell.sh`; the [folder README](../../scripts/framework/pending/devcontainer/certs/README.md) gives the steps. Then pick one
route for the commands of this page:

- **Command line.** Run each command through `bash scripts/framework/dev-shell.sh`, as written below. The script runs it in
  the Dev Container with the repository as the working directory.
- **VS Code** with the Dev Containers extension. Open the clone folder and run
  **Dev Containers: Reopen in Container**. In its terminal, run the commands without the
  `bash scripts/framework/dev-shell.sh` prefix.

Every command runs from the repository root.

## Part A. Host tests

### 1. Host tests

Plain C tests of the portable code, with no Zephyr, from the repository root:

```bash
bash scripts/framework/dev-shell.sh bash -c 'cmake -S tests/framework/host -B build/host -G Ninja -DWORKLOAD_SANITIZE=OFF && cmake --build build/host && ctest --test-dir build/host --output-on-failure'
```

A pass ends with `100% tests passed`. CI also runs them with the sanitizers on, in another build folder:

```bash
bash scripts/framework/dev-shell.sh bash -c 'cmake -S tests/framework/host -B build/host-asan -G Ninja -DWORKLOAD_SANITIZE=ON && cmake --build build/host-asan && ctest --test-dir build/host-asan --output-on-failure'
```

[Run the host tests](native-setup.md#run-the-host-tests) has the details.

### 2. Tooling tests and the boundary check

The tooling tests read the repository's scripts, workflows, build files and documents. The boundary check
checks the include rules of the source trees against the headers of the pinned Crux:

```bash
bash scripts/framework/dev-shell.sh python -m unittest discover -s tests/framework/tooling
bash scripts/framework/dev-shell.sh python scripts/framework/check_boundary.py --crux-root .
```

The tests end with `Ran <n> tests in <t>s` and `OK` (or `OK (skipped=<m>)`), and the check prints
`boundary check passed`. The other checks of CI (format, static analysis, SPDX) run through the same script, for
example `bash scripts/framework/dev-shell.sh bash scripts/framework/check-format.sh`;
[Commands inside the container](dev-container.md#commands-inside-the-container) lists them.

## Part B. The `native_sim` scenarios

### 3. Fetch the Mbed TLS modules

The base image and its scenarios use the Mbed TLS profile of Crux, so the workspace needs the Mbed TLS modules.
They are in the optional group `crux-secure-management`, which is off in `west.yml`. These commands are those of
the `base` job of CI: they check that switching the group on would fetch only the Mbed TLS modules, switch it on
in the workspace and fetch them. Run them once per workspace:

```bash
bash scripts/framework/dev-shell.sh bash -c 'cd .. && west list --all -f "{name} {active}" > list-default.txt && python crux/scripts/framework/check_mbed_only.py --mode default < list-default.txt && west config --local manifest.group-filter -- +crux-secure-management && west list --all -f "{name} {active}" > list-mbed.txt && python crux/scripts/framework/check_mbed_only.py --mode mbed --baseline list-default.txt < list-mbed.txt && west update'
```

It ends without an error, and `modules/crypto/mbedtls` and `modules/crypto/tf-psa-crypto` exist in the workspace
folder. If a check fails, it prints the project that would be fetched and nothing is fetched.

### 4. One `native_sim` run

`native_sim` is a simulated Zephyr board that runs as an ordinary program on the host. Twister, Zephyr's test
runner, builds and runs every scenario of the base image in `tests/framework`, as the `base` job does:

```bash
bash scripts/framework/dev-shell.sh west twister -p native_sim/native/64 -T tests/framework --exclude-tag product --inline-logs --clobber-output -O twister-out-base
```

It ends like this (the end of each line cut):

```text
INFO    - 11 of 11 executed test configurations passed (100.00%), 0 built (not run), 0 ...
INFO    - 38 of 38 executed test cases passed (100.00%) on 1 out of total ... platforms ...
```

All 11 Twister ids of the [scenario table](native-setup.md#run-the-base-image-scenarios) must be there and
passed. A lower count means that a scenario did not run.

The command runs in the clone (`dev-shell.sh` starts there), so `-T tests/framework` is relative to the clone. Twister writes its output to `twister-out-base` in the clone, with a build folder for each scenario, and
`--inline-logs` prints the output of a failed scenario. The host tests build under `build/`. `.gitignore` excludes
both.

## Part C. Run on your board

Part C builds the base image for a board and hands over to the board route. Building needs no board. Running one
needs the owner's authorisation ([glossary](glossary.md#people-and-board-procedures)). The
[roadmap](roadmap.md#what-has-run-on-a-board) records the board runs.
The [supported boards](repository-readme.md#supported-boards) are listed in the README, and the [board route](board-bring-up.md) runs an image on one.

### 5. Build the base image for the RT1060-EVKB

This is the cross-build of the base image that the `base` job of CI runs. It needs the Mbed TLS modules of step 3:

```bash
bash scripts/framework/dev-shell.sh west build -p always -b 'mimxrt1060_evk@B//qspi' -d build/base tests/framework/fixture/image -- -DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON "-DEXTRA_CONF_FILE=conf/base.conf" "-DEXTRA_DTC_OVERLAY_FILE=boards/net.overlay;boards/management.overlay;boards/retained.overlay"
```

The image is `build/base/zephyr/zephyr.bin` in the clone, next to `zephyr.meta`.

### 6. Flash and debug the board

[Board bring-up](board-bring-up.md) connects the probe, links the Crux board page for flash and debug, and adds
this repository's image, its VS Code tasks and debug profiles and the network and console values of the base image.

## Next steps

- Make a first change, from a branch to a pull request: [first-change.md](first-change.md).
- Look up a failure by its message: [troubleshooting.md](troubleshooting.md).
- Pick the next page from the [README](repository-readme.md#where-to-read-next).
