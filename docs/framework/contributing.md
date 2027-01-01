# Framework checks

This page is for anyone who changes the framework: what it is, which trees the boundary check reads, the local
commands, the CI jobs and tiers, why CI is the reference, the workspace manifest, the scope of the static analysis and the [source map](#source-map). The rules are in
[CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework); this page gives the facts that those rules refer to.

## What the framework is, and is not

The framework is the optional layer in `framework/` of this repository and uses the Crux components only through their public and approved
composition interfaces, so that a gap in those interfaces shows up here and is reported as an issue.
As a downstream integration project, it checks Crux against a real consumer: CI builds it against the Crux components of the same clone ([Build and test](#build-and-test)).

- The framework is the optional layer of Crux for building products: it is part of the Zephyr module `crux`, composes
  the Crux services of a device, and comes with a base image that runs those services and no
  application. Products import `crux` and add their application.
- It is not a product. It adds no interface to a Crux component; its own public headers are a framework interface. A product is a firmware
  repository outside this one that imports `crux`.
- It is not evidence for any Crux security claim. That evidence lives in Crux.
- The build configurations `minimal` and `base` are built in CI. `base`: the image with every
  framework service and no application. `minimal`: a build check of Crux and Zephyr alone, the first build
  a new board must pass. Both are defined in the [glossary](../glossary.md#framework-and-build-configurations).
- Of the images that `main` builds, only boot log lines of `base` across resets are recorded from a board
  ([board record](../evidence/framework/base-reset-buttons.md)). The other board record is of the `net` image, which `main` does not
  build ([board record](../evidence/framework/s2-first-board-run.md)), and a change must not claim otherwise.

## The boundary

`scripts/framework/check_boundary.py` checks what the source trees may include. It runs in CI as the
`Boundary check` job. Details and reasons are in [docs/framework/composition-zone.md](composition-zone.md), and
the rules for changing the boundary are in [CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework).
`<crux/framework*.h>` and `<crux/app*.h>` are the framework's own interface headers in `framework/include/crux` (the
test-only `<crux/framework_test.h>` is in `framework/test/include/crux`), not Crux component headers; the check reads
those names before the Crux rules.

| Tree | May include | Fails |
|---|---|---|
| `tests/framework/fixture/image/src` (`main()` of `base` and `minimal`) | ISO C, public `<crux/NAME.h>` headers except the frozen three, its own tree, `<crux/framework*.h>` and `<crux/app*.h>` | any Zephyr header, the Sockets profile, `<crux/thread.h>`, `<crux/sync.h>`, `<crux/serial.h>`, `<crux/file_zephyr.h>`, `<crux/web_zephyr.h>`, `<crux/cli_zephyr.h>`, `<crux/service_priority_zephyr.h>`, `<crux/credential_store_zephyr.h>`, `<crux/configuration_zephyr.h>`, `<crux/ssh_zephyr.h>` and any other `<crux/NAME_zephyr.h>` or `<crux/NAME_linux.h>` composition interface, a header of `framework/` |
| `framework/include/` and `framework/test/include/` (the interface headers and the test-only header of the framework) | ISO C, public `<crux/NAME.h>` headers except the frozen three, `<crux/framework*.h>` and `<crux/app*.h>`, its own tree | any Zephyr header, the Sockets profile, a composition interface, a header of `framework/` |
| `framework/src` (the portable core) | ISO C, public `<crux/NAME.h>` headers except the frozen three, its own tree, `<crux/framework*.h>` and `<crux/app*.h>` | any Zephyr header, the Sockets profile, a composition interface, a header of a zone or of `tests/framework/fixture/image/src` |
| `framework/compose/` (the composition zone of the module) | ISO C, public `<crux/NAME.h>` headers, `<crux/file_zephyr.h>`, `<crux/web_zephyr.h>`, `<crux/cli_zephyr.h>`, `<crux/service_priority_zephyr.h>`, `<crux/credential_store_zephyr.h>`, `<crux/configuration_zephyr.h>`, `<crux/ssh_zephyr.h>`, `zephyr/fs/fs.h`, `zephyr/devicetree.h`, `zephyr/net/tls_credentials.h`, its own tree, header files (`.h`) of `framework/src` | the Sockets profile, a Crux private or port header, any other Zephyr header, vendor and third-party headers, `<crux/framework*.h>` and `<crux/app*.h>`, `tests/framework/fixture/image/src` |
| `framework/ports/zephyr/` (the adapter zone of the module) | ISO C, public `<crux/NAME.h>` headers except the frozen three, `zephyr/kernel.h`, `zephyr/net/sntp.h`, `zephyr/task_wdt/task_wdt.h`, `zephyr/retention/retention.h`, `zephyr/fatal.h`, `zephyr/sys/reboot.h`, `zephyr/device.h`, `zephyr/devicetree.h`, `zephyr/debug/coredump.h`, `zephyr/drivers/retained_mem.h`, `zephyr/drivers/flash.h`, `zephyr/storage/flash_map.h`, its own tree, header files (`.h`) of `framework/src` | the Sockets profile and other POSIX headers, the frozen three, any composition interface, a Crux private or port header, any other Zephyr header, vendor and third-party headers, `<crux/framework*.h>` and `<crux/app*.h>`, `tests/framework/fixture/image/src` |
| `tests/framework/fixture` (the fixture application of the scenarios) | ISO C, public `<crux/NAME.h>` headers except the frozen three, `<crux/framework*.h>` and `<crux/app*.h>`, `zephyr/kernel.h`, its own tree | any other Zephyr header, the Sockets profile, a composition interface, a header of `framework/` |
| `templates/product/app` (the template application) | ISO C, public `<crux/NAME.h>` headers except the frozen three, `<crux/framework*.h>` and `<crux/app*.h>`, its own tree | any Zephyr header, the Sockets profile, any `<crux/NAME_zephyr.h>` or `<crux/NAME_linux.h>` composition interface, a header of another tree |

A C or C++ source or header under `tests/framework/fixture/image/`, `framework/`, `tests/framework/fixture/` or
`templates/product/app/` (`MODULE_TREES` of the script) that is in none of these trees fails.

Any other include fails, and so does an include whose operand is a macro, because it cannot be checked.
The check reads includes only, so do not add include paths in CMake: `tests/framework/fixture/image/CMakeLists.txt`,
`framework/management/management.cmake` and `framework/management/entropy.cmake` are checked for that.
The module's build file `framework/CMakeLists.txt` adds `framework/include/` to the interface target that an
image links, and `framework/test/include/` only when `CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION` is enabled.

A boundary that a change can step over says nothing about what a real consumer can use, and it would hide the
gap that the framework exists to find, so the check has no exception, waiver or per-file opt-out.

## Build and test

Tooling tests run locally.
They need Python with PyYAML (CI uses Python 3.12); the tests that read the CI map file need Python 3.11 or later and skip on an older one:

```bash
python3 -m venv .venv && . .venv/bin/activate && python -m pip install pyyaml
python -m unittest discover -s tests/framework/tooling -v
python scripts/framework/check_boundary.py
```

The format check and the static analysis run locally with the pinned tools, from the repository root:

```bash
python3 -m pip install clang-format==18.1.8
scripts/check-format.sh
CLANG_TIDY=clang-tidy-18 python3 scripts/framework/analyze_host.py
```

For the Zephyr builds and the Twister runs, [CI is the reference](#ci-as-the-reference).
The checks are the framework jobs of [`scripts/ci/checks.toml`](../../scripts/ci/checks.toml), the one map file of Crux CI: the jobs whose names start with `framework-` ([framework jobs](../ci.md#framework-jobs)).
A workflow installs runner packages with [`scripts/ci/apt-install.sh`](../../scripts/ci/apt-install.sh), which reads only the Ubuntu archive, so a third-party source of the runner image cannot fail the job.
On GitHub the jobs of [`.github/workflows/framework.yml`](../../.github/workflows/framework.yml), and on Jenkins the stages named `framework-*` of the root [`Jenkinsfile`](../../Jenkinsfile), only set up a runner and call `scripts/ci/run-tier.sh` with the map file job ([CI tiers](#ci-tiers)). No Jenkins run of them is recorded yet.

| Jobs | Checks | When |
|---|---|---|
| `framework-tooling`, `framework-pins`, `framework-host-OFF`, `framework-host-ON`, `framework-minimal`, `framework-base`, `framework-boundary`, `framework-patch-style`, `framework-static`, `framework-template`, `framework-product-integration` | `Tooling tests` (with the checks `spdx`: `scripts/framework/check_spdx.py`, and `template-check`: `scripts/framework/check_template.py` over the build files and paths of `templates/product/app/`, part of boundary check B-1), `West pins`, `Host tests` (sanitizer off and on; with sanitizer off every night the libFuzzer targets of `tests/framework/host/fuzz` with `host-fuzz`), `minimal build` (`tests/framework/fixture/image/prj.conf` alone), `base build` (the base image: it fetches the Mbed TLS modules, with the group switched on in its own runner, then runs Twister on `native_sim` for the scenarios in `tests/framework`, which build the framework from the Zephyr module, clang-tidy over the application scenario's sources with `scripts/framework/analyze_zephyr.py`, a configure that must refuse a start prerequisite on a left-out service, then the RT1060-EVKB build and its SBOM with `scripts/framework/release/check_sbom.py`, the two checks of the [update commands](capabilities.md#update-commands) with `scripts/framework/check-update-image.sh` (a scenario on `native_sim` and the RT1060-EVKB build of the base image with the commands; the script fetches MCUboot), and every night its known vulnerabilities with `scripts/ci/match-vulnerabilities.sh` and the RT1060-EVKB build of a copy of the application template with `tests/framework/template/run.sh`, and last, outside the fast tier, the `native_sim` line coverage report `native-sim-coverage`), `Boundary check` (boundary check B-2, the includes and links of `framework/`, with the include check script of the Crux style kit as a further check), `Patch style` (Zephyr's checkpatch, rule BRACES, on the changed C lines, with `scripts/check-patch.sh`), `Static analysis` (clang-tidy 18 over the host-built sources with `scripts/framework/analyze_host.py`, which prints the list of tracked sources not analysed; any finding fails the job; the format check, clang-format 18.1.8 over every tracked C file with `scripts/check-format.sh`, runs in Crux's `host` job), `application template` (a copy of the application template `templates/product/` joins its own workspace by the steps of its README and builds, runs and tests on `native_sim`: boundary check B-1), and every night `product integration` (a fixture product imports this repository into a west workspace of its own and runs on `native_sim`, with the SBOM and the known vulnerabilities of its image) (names shortened) | every change except a documentation-only one while it is developed (the `Tooling tests` job runs for that too), pushes to `main`, nightly; `product integration` nightly only |
| `framework-budget-minimal`, `framework-budget-base` | `Budget` for `minimal` and `base`: static resource use against `tests/framework/fixture/image/budgets/limits.json` (the `base` row fetches the Mbed TLS modules in its own runner) | every change except a documentation-only one while it is developed, pushes to `main`, nightly |
| `framework-devcontainer` | `Dev container`: builds the image of Crux's `.devcontainer/` (without the J-Link software) and runs in it, through `scripts/ci/devcontainer-exec.sh` after `scripts/bootstrap.sh zephyr` and the switch to the framework's manifest of the [Tutorial](tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest), the tooling tests, the format check, the static analysis, the host tests (sanitizer off and on), both boundary checks, and, after it switched the Mbed TLS group on as the `base build` job does, the `native_sim` scenarios of `tests/framework` and the RT1060-EVKB cross-build of the base image with its output and configuration checks. The tools that both install have the same pins in `tool_pins` of `scripts/bootstrap.sh` and in CI: cmake, ninja and west as in `framework.yml`, and clang-format as in the "Install host tools" step of the `host` job in `.github/workflows/host.yml`. `tests/framework/tooling/test_devcontainer.py` compares them | pull requests and pushes to `main` that change `.devcontainer/`, `scripts/bootstrap.sh`, `scripts/bootstrap-zephyr.sh`, `west.yml`, `scripts/ci/` or the workflow, nightly, and by hand |
| `framework-rebuild` | builds the base image twice at different paths and compares `zephyr.bin` and `firmware_identity` | by hand, nightly, and pull requests that change the workflow, `scripts/framework/release/` or `scripts/ci/` |
| `framework-release` | dry run of the release flow for the base image, publishes nothing | by hand, nightly, and pull requests that change the workflow, `scripts/framework/release/`, `west.yml` or `scripts/ci/` |

`.github/workflows/ci.yml` calls `framework.yml`, and its `ci-gate` job needs it. Every RT1060-EVKB build requires
the verified Zephyr baseline (`-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`). A green CI result does not replace
review, and a build in CI is not a run on a board.

### CI as the reference

[CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework) says that CI is the reference for the Zephyr builds and the Twister runs, that a local
result does not replace CI, and that a change to `tests/framework/fixture/image/`, `conf`, overlays or the scenarios
takes its evidence from CI, with the pull request saying so. It states the rule and gives no reason. What the
repository's own files show:

- CI is one environment with pinned versions: `ubuntu-24.04` on x86_64, Python 3.12, CMake 3.28.4, Ninja 1.11.1,
  west 1.5.0, the Zephyr SDK 1.0.1 and a fixed package list (`.github/workflows/framework.yml`). A reviewer can open the
  same job logs for every change, and a number in them (a size, a Twister count, an image hash) was produced under
  the same conditions as the one before it.
- A local environment differs, for example in the compiler ([adding-a-capability.md](adding-a-capability.md)).
  CI covers only x86_64 Ubuntu, and so does the job that runs the [Dev Container](getting-started.md#dev-container).
  Arm64 hosts have no test beyond one set-up of the virtual environment in an arm64 `ubuntu:24.04` container
  ([arm64 hosts](../build.md#development-environment)), WSL2 hosts have none, and nobody has run the Dev Container on WSL2.
- A Zephyr workspace is large. `west update` and the SDK install take a long time and a lot of disk (see
  [What you need first](native-setup.md#what-you-need-first)), so a local build is optional.

GitHub Actions logs expire ([retention period](https://docs.github.com/en/organizations/managing-organization-settings/configuring-the-retention-period-for-github-actions-artifacts-and-logs-in-your-organization), 90 days by default), so a run number cited in a document, and the logs behind the roadmap, will stop resolving. The result itself
belongs in the issue or pull request, or an evidence record, as "Validation and evidence" in [AGENTS.md](../../AGENTS.md) asks.

So the local commands of the [Tutorial](tutorial.md) and of [Set up without the Dev Container](native-setup.md), which are the CI commands for a local `native_sim` run, are a convenience for finding a failure before you push. A local failure that CI does not show is a difference in your host to look at, not
a reason to change a check.

### CI tiers

The framework jobs run in the tiers of Crux, from the same entry point and map file, as the [Crux CI page](../ci.md#framework-jobs) describes.
The parts of the framework are the `framework-*` entries of `[components]` in `scripts/ci/checks.toml`.
To see what a tier selects for the current branch, or to run one check, from the clone in the workspace folder:

```bash
scripts/ci/run-tier.sh fast --plan
scripts/ci/run-tier.sh full --job framework-base --check base-config
```

A check that builds needs the workspace that `scripts/ci/prepare-job.sh` sets up.
A new framework check goes into `scripts/ci/checks.toml`, and its id into `EXPECTED_FULL` in `tests/framework/tooling/test_ci_tiers.py`.

## The workspace manifest

The framework is part of the Crux repository and is built from the same clone. Its CI workspace uses
[`scripts/ci/west-framework.yml`](../../scripts/ci/west-framework.yml), which imports
Crux's own `west.yml` without the wolf projects and keeps picolibc on; [dependencies.md](dependencies.md)
lists every project and the rules of the optional groups. A revision changes in Crux's `west.yml` under
Crux's rules. The `West pins` job checks that picolibc's entry in `west-framework.yml` equals Crux's, with a
negative control that must fail.

The optional groups stay off in every job except `base build`, the `Budget` row of `base`, the
`Dev container`, rebuild and release dry run jobs, which build the base image, the `application template`
job and the nightly `product integration` job. Those jobs switch `crux-secure-management` on in their
own runner or workspace, only after `scripts/framework/check_mbed_only.py` has checked the resolved project
list, so that only the Mbed TLS modules are fetched. The other projects of that group are not under the
Apache-2.0 terms of this repository, and the name blocklist keeps them out.

The release dry run prints the release manifest with the identity's definition
([release.md](release.md#what-the-bundle-holds)); a pull request that moves the base image quotes it, as
[CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework) requires.

## Static analysis and coding standard

The scripts and workflows named here are the source of truth; the counts of sources that are not analysed follow the current tree.

- **Format.** clang-format 18.1.8 over every tracked C file is a gate: `scripts/check-format.sh`, the one format check of the repository, in Crux's `host` job.
- **clang-tidy.** clang-tidy 18 with Crux's root `.clang-tidy`, the one configuration of the repository, whose header filter covers `framework/` (checks from `bugprone`, `clang-analyzer`,
  `performance` and `portability`; warnings are errors) runs over the 116 sources that the host tests
  build: `scripts/framework/analyze_host.py`, in the `Static analysis` job (`framework-static`). `.clang-tidy` also lists
  `readability-identifier-naming` without options, so it checks no naming rule. The script prints the
  tracked sources that it did not analyse, 64: the sources that the host tests do not build,
  because they need Zephyr or Crux headers or Kconfig values. It does so without failing.
- **clang-tidy on the Zephyr sources.** `scripts/framework/analyze_zephyr.py` (check `static-analysis-zephyr`, `base build` job) runs the same analysis over this repository's sources in the compile database of the application scenario's `native_sim` build: the framework, the fixture application and the scenario. It drops the GCC options that clang refuses; any finding fails.
- **The 64 not analysed by the host analysis.** 17 of those 64 are product sources (`tests/framework/fixture/image/`, `framework/`, `templates/product/app/`), built with
  `-Wall -Wextra -Werror` as `tests/framework/fixture/image/CMakeLists.txt`, `framework/compose/CMakeLists.txt`, `framework/CMakeLists.txt` and
  `templates/product/app/CMakeLists.txt` set. The other 47 are the `native_sim` scenario
  sources (`tests/framework/*/src/*.c`, the helpers `tests/framework/common/*.c`, the fixture application `tests/framework/fixture/fixture.c`, `tests/framework/product_integration/src/test_*.c`): the CMake
  files of the scenarios set those flags on the product sources that they pull in, not on the scenario source.
- **Other gates.** The include rules (`scripts/framework/check_boundary.py` and the Crux product include check,
  both in the `Boundary check` job) and the resource limits (the `Budget` jobs of `.github/workflows/framework.yml`).
- **Headers and patch style.** `scripts/framework/check_spdx.py` (the check `spdx` of `Tooling tests`)
  requires the licence identifier line in first-party C, CMake, Kconfig, Python and shell files, and
  keeps a list of one older script that lacks it. `scripts/check-patch.sh` (the `Patch style` job) runs
  Zephyr's checkpatch with the rule BRACES on the changed C lines of a change.
- **Coverage and secrets.** The check `coverage-host-gate` of the Host coverage job (`coverage-host`, in `.github/workflows/coverage.yml`) is the one coverage gate of the repository: `scripts/coverage-host.sh` builds the host tests with `--coverage` beside Core's Host tests, and the gate fails when the line total of `framework/src/` or of Core's `components/`, each on its own, is below 96 percent (`scripts/coverage-summary.py --fail-under-line`). It runs for every change to the framework's host-tested sources. Only an approved change raises the threshold, and it is never lowered to pass ([test coverage](../../tests/suites.md#test-coverage)). The check `native-sim-coverage` of the `base build` job reports the line coverage of the `native_sim` scenarios over this repository's sources with gcovr, in the job summary, without a threshold: low coverage never fails the check; a failing run does. The check `secret-scan`, in a job of its own, runs Gitleaks over every tracked file of the repository and fails on a finding ([secret scan](../ci.md#secret-scan)).
- **Not done.** There is no linting of Python, shell, YAML and CMake. Parts of the Zephyr-side glue are not run by any test: the clock check of `minimal` in `composition.c` and the script of the web management page.

These are the configured automated checks of this repository, not a claim of MISRA C, CERT C, security
or functional-safety compliance. The Crux platform states its own position in its
[coding guidelines](https://github.com/wonny-labs/crux/blob/751e04aead779ac08e438ec1e2640e57fc50e9fe/docs/coding-guidelines.md),
read at that commit.

Known gaps, not scheduled: of the 64 sources above, those of `tests/framework/fixture/image/` and of the scenarios other than the application scenario have no clang-tidy analysis.

The framework's names use the Crux area words `framework` and `app` ([glossary](../glossary.md#framework-and-build-configurations)): its C names start with `crux_framework_` or `crux_app_` and its macros, enumerators and header guards with `CRUX_FRAMEWORK_` or `CRUX_APP_`, and `tests/framework/fixture/image/`, `framework/` and `include/` define no other `crux_` or `CRUX_` name. Its headers are `<crux/framework.h>`, `<crux/app.h>` and `<crux/app_management.h>`, and its CMake alias target is `crux::framework`, a CMake target name and not a C++ namespace.
Its Kconfig symbols are the enabling symbol `CRUX_FRAMEWORK` and the options `CRUX_FRAMEWORK_`; they are the framework's own symbols, not Crux platform symbols of a component.

A Crux test image (`tests/board_images/integration_probe/Kconfig`) defines
`CONFIG_CRUX_INTEGRATION_PROBE`. Crux System refuses a configuration that enables it, as a further
owner of the native watchdog next to `WDT_SHELL`, `HWINFO_SHELL` and `TASK_WDT_HW_FALLBACK`
(`components/system/ports/zephyr/CMakeLists.txt`). The framework never defines that symbol.

## Source map

Top-level directories and files:

| Path | What it holds |
|---|---|
| `tests/framework/fixture/image/` | The Zephyr application, described below. |
| `framework/`, `zephyr/` | The framework (`framework/`) in the Zephyr module that `zephyr/module.yml` describes; see [The framework](architecture.md#the-framework). |
| `tests/framework/` | The `native_sim` scenarios of the framework and the base image, with the fixture application (they need the Mbed TLS modules); `host/` (C tests of the portable core that run on the build host, and the fuzz targets); `product_integration/` (the nightly product check) and `template/` (the application template check, in the full tier, which a documentation-only change skips while it is developed: [selection rules](../ci.md#selection-rules)); `tooling/` (Python tests of the scripts, workflows, documents and build files). |
| `scripts/framework/` | `check_board_names.py` (checks that no C source or header of the framework module, the application interface or the base image names a board or an SoC, criterion 30), `check_boundary.py` (the include check), `check_retired_prefix.py` (check B-4: fails on any retired framework name of the former separate framework repository outside the retained records), `check_mbed_only.py` (checks that the Crux import cannot activate the GPL stacks), `check_settings_sources.py` (checks that a build with Crux's Settings File provider compiles none of its sources from Crux's `tests/`, criterion 32), `check_template.py` (checks that the build files of the application template's `app/` add nothing from outside the folder and that no file of it holds an absolute path or a path that leaves it), `check_tls_policy.py` (checks the protocols, cipher suites and stated device key type in the resolved configuration of the base image, criterion 39), `check_update_callers.py` (checks that no object from outside Crux calls the update agent, see [Update commands](capabilities.md#update-commands)), `check-update-image.sh` (builds and runs the scenario of the update commands on `native_sim`, or builds the base image with them for the board), `analyze_host.py` (clang-tidy over the host-built sources, then the list of sources it did not analyse), `analyze_zephyr.py` (clang-tidy over this repository's sources in a `native_sim` compile database), `check_spdx.py` (checks that the first-party C, CMake, Kconfig, Python and shell files start with the licence identifier line), `check_include_domains.py` (runs the product include check and its wrapper of this tree over the framework's files; see [dependencies.md](dependencies.md#include-check)), `framework_trees.py` (the paths of the framework that its repository-wide checks read), `migrate_names.py` with its table `rename-map.tsv` (renames framework names to Crux names; `--check` lists those still pending), `build-board.sh` (the board build of `base` or `minimal` for the VS Code tasks and debug profiles, see [the board route](board-bring-up.md#vs-code-tasks-and-debug-profiles)), and `run-native-sim.sh` (builds and runs the base image on `native_sim` for use by hand, see [Run the base image on your PC](native-sim-interactive.md)). |
| `scripts/framework/budgets/` | `collect.py` (reads a build log into a measurement), `check.py` (compares a measurement with the limits in `tests/framework/fixture/image/budgets/limits.json`, the declared minimum free percent per memory region and configuration) and `delta.py` (compares a measurement with the size baseline in `tests/framework/fixture/image/budgets/baseline.json` and warns on growth of 2 percent or more, without failing the job). |
| `scripts/framework/release/` | The release bundle tools: `assemble_bundle.py`, `check_sbom.py`, `check_triage.py` (checks the OpenVEX triage records in `triage.openvex.json` against the known vulnerabilities of a release), `rebuild_compare.py` and `parse_spdx.py`. Crux's `scripts/check-release-bundle.py` checks the bundle against `docs/schemas/release-manifest.schema.json`. Hashes and identities only; no image is ever published. |
| `templates/product/` | The application template that a product team copies once to start a product repository: `west.yml` (imports Crux, pinned at a full commit by the joining steps) and `app/` (`main()` in `src/main.c`, the descriptor in `src/app.c`, the board files and a first test), with Crux's driver and style kits; see [templates/product/README.md](../../templates/product/README.md). |
| `docs/framework/` | This documentation: [architecture.md](architecture.md), [glossary.md](glossary.md), [adding-a-capability.md](adding-a-capability.md), [roadmap.md](roadmap.md), the [Tutorial](tutorial.md), [Getting started](getting-started.md), [board-bring-up.md](board-bring-up.md), [composition-zone.md](composition-zone.md), [dependencies.md](dependencies.md). |
| `.github/workflows/` | `ci.yml` (Crux's gate, which calls the framework workflow), `framework.yml` (the framework jobs of `scripts/ci/checks.toml`: tooling tests, west pins, host tests, the `minimal` and `base` builds, the boundary check, the patch style, static analysis, the application template check, the budgets, the Dev container, rebuild and release dry run jobs, and the nightly product integration check; see [Build and test](#build-and-test)). |
| `west.yml` | Crux's west manifest. `scripts/ci/west-framework.yml` is the manifest of the framework's CI workspace. |
| `README.md`, `CONTRIBUTING.md`, `LICENSE` | Crux's own root files. `CONTRIBUTING.md` holds the rules for the framework too. The framework's checks, release flow and security policy are in `docs/framework/`: this page, [release.md](release.md), [security.md](security.md). |

Inside `tests/framework/fixture/image/`:

| Path | What it holds |
|---|---|
| `CMakeLists.txt`, `Kconfig`, `prj.conf` | The build, an application Kconfig file with no option of its own, and the base configuration of every image (`prj.conf` alone is `minimal`). |
| `conf/base.conf` | The fragment of the base image. |
| `boards/` | Devicetree overlays. `mimxrt1060_evk_mimxrt1062_qspi.overlay` sets LPUART1 as the log UART and LPUART3 as `crux-serial0` and is not passed on any CI command line (Zephyr applies a board-named overlay automatically); `net.overlay`, `management.overlay` and `retained.overlay` are passed by CI for the base image. |
| `src/main.c`, `composition.[ch]` | `main()`, and the clock check of `minimal`. |

The two board records under `docs/evidence/framework/` record what the framework's images showed on a board. Each
statement in them is labelled as measured, recorded or not shown.

## Commits and pull requests

The rules are in CONTRIBUTING.md: [Git workflow](../../CONTRIBUTING.md#git-workflow),
[commit messages](../../CONTRIBUTING.md#commit-messages) and
[pull requests and review](../../CONTRIBUTING.md#pull-requests-and-review). The framework adds the evidence that a
pull request states for the base image ([CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework)).

## Review

A material change gets an independent review, with the verdict `PASS`, `REVISE` or `ESCALATE`, as
[CONTRIBUTING.md](../../CONTRIBUTING.md#pull-requests-and-review) says. The reviewer's checklist is
[reviewing.md](reviewing.md).
