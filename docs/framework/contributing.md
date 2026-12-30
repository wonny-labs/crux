# Framework checks

This page is for anyone who changes the framework: what it is, which trees the boundary check reads, the local
commands, the CI jobs and tiers, the workspace manifest and the scope of the static analysis. The rules are in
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
| `framework/ports/zephyr/` (the adapter zone of the module) | ISO C, public `<crux/NAME.h>` headers except the frozen three, `zephyr/kernel.h`, `zephyr/net/sntp.h`, `zephyr/task_wdt/task_wdt.h`, `zephyr/retention/retention.h`, `zephyr/fatal.h`, `zephyr/sys/reboot.h`, `zephyr/device.h`, `zephyr/devicetree.h`, `zephyr/debug/coredump.h`, `zephyr/drivers/retained_mem.h`, its own tree, header files (`.h`) of `framework/src` | the Sockets profile and other POSIX headers, the frozen three, any composition interface, a Crux private or port header, any other Zephyr header, vendor and third-party headers, `<crux/framework*.h>` and `<crux/app*.h>`, `tests/framework/fixture/image/src` |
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

CI is the reference for the Zephyr builds and the Twister runs.
[docs/framework/native-setup.md](native-setup.md) gives the CI commands for a local `native_sim` run,
and a local result does not replace CI.
The checks are the framework jobs of [`scripts/ci/checks.toml`](../../scripts/ci/checks.toml), the one map file of Crux CI: the jobs whose names start with `framework-` ([framework jobs](../ci.md#framework-jobs)).
A workflow installs runner packages with [`scripts/ci/apt-install.sh`](../../scripts/ci/apt-install.sh), which reads only the Ubuntu archive, so a third-party source of the runner image cannot fail the job.
On GitHub the jobs of [`.github/workflows/framework.yml`](../../.github/workflows/framework.yml), and on Jenkins the stages named `framework-*` of the root [`Jenkinsfile`](../../Jenkinsfile), only set up a runner and call `scripts/ci/run-tier.sh` with the map file job ([CI tiers](#ci-tiers)). No Jenkins run of them is recorded yet.

| Jobs | Checks | When |
|---|---|---|
| `framework-tooling`, `framework-pins`, `framework-host-OFF`, `framework-host-ON`, `framework-minimal`, `framework-base`, `framework-boundary`, `framework-patch-style`, `framework-static`, `framework-template`, `framework-product-integration` | `Tooling tests` (with the checks `spdx`: `scripts/framework/check_spdx.py`, and `template-check`: `scripts/framework/check_template.py` over the build files and paths of `templates/product/app/`, part of boundary check B-1), `West pins`, `Host tests` (sanitizer off and on; with sanitizer off every night the libFuzzer targets of `tests/framework/host/fuzz` with `host-fuzz`), `minimal build` (`tests/framework/fixture/image/prj.conf` alone), `base build` (the base image: it fetches the Mbed TLS modules, with the group switched on in its own runner, then runs Twister on `native_sim` for the scenarios in `tests/framework`, which build the framework from the Zephyr module, clang-tidy over the application scenario's sources with `scripts/framework/analyze_zephyr.py`, a configure that must refuse a start prerequisite on a left-out service, then the RT1060-EVKB build and its SBOM with `scripts/framework/release/check_sbom.py`, the two checks of the [update commands](capabilities.md#update-commands) with `scripts/framework/check-update-image.sh` (a scenario on `native_sim` and the RT1060-EVKB build of the base image with the commands; the script fetches MCUboot), and every night its known vulnerabilities with `scripts/ci/match-vulnerabilities.sh` and the RT1060-EVKB build of a copy of the application template with `tests/framework/template/run.sh`, and last, outside the fast tier, the `native_sim` line coverage report `native-sim-coverage`), `Boundary check` (boundary check B-2, the includes and links of `framework/`, with the include check script of the Crux style kit as a further check), `Patch style` (Zephyr's checkpatch, rule BRACES, on the changed C lines, with `scripts/check-patch.sh`), `Static analysis` (clang-tidy 18 over the host-built sources with `scripts/framework/analyze_host.py`, which prints the list of tracked sources not analysed; any finding fails the job; the format check, clang-format 18.1.8 over every tracked C file with `scripts/check-format.sh`, runs in Crux's `host` job), `application template` on every change (a copy of the application template `templates/product/` joins its own workspace by the steps of its README and builds, runs and tests on `native_sim`: boundary check B-1), and every night `product integration` (a fixture product imports this repository into a west workspace of its own and runs on `native_sim`, with the SBOM and the known vulnerabilities of its image) (names shortened) | every change except a documentation-only one while it is developed (the `Tooling tests` job runs for that too), pushes to `main`, nightly; `product integration` nightly only |
| `framework-budget-minimal`, `framework-budget-base` | `Budget` for `minimal` and `base`: static resource use against `tests/framework/fixture/image/budgets/limits.json` (the `base` row fetches the Mbed TLS modules in its own runner) | every change except a documentation-only one while it is developed, pushes to `main`, nightly |
| `framework-devcontainer` | `Dev container`: builds the image of Crux's `.devcontainer/` (without the J-Link software) and runs in it, through `scripts/ci/devcontainer-exec.sh` after `scripts/bootstrap.sh zephyr` and the switch to the framework's manifest of the [Tutorial](tutorial.md#3-switch-the-workspace-to-the-frameworks-manifest), the tooling tests, the format check, the static analysis, the host tests (sanitizer off and on), both boundary checks, and, after it switched the Mbed TLS group on as the `base build` job does, the `native_sim` scenarios of `tests/framework` and the RT1060-EVKB cross-build of the base image with its output and configuration checks. The tools that both install have the same pins in `tool_pins` of `scripts/bootstrap.sh` and in CI: cmake, ninja and west as in `framework.yml`, and clang-format as in the "Install host tools" step of the `host` job in `.github/workflows/host.yml`. `tests/framework/tooling/test_devcontainer.py` compares them | pull requests and pushes to `main` that change `.devcontainer/`, `scripts/bootstrap.sh`, `scripts/bootstrap-zephyr.sh`, `west.yml`, `scripts/ci/` or the workflow, nightly, and by hand |
| `framework-rebuild` | builds the base image twice at different paths and compares `zephyr.bin` and `firmware_identity` | by hand, nightly, and pull requests that change the workflow, `scripts/framework/release/` or `scripts/ci/` |
| `framework-release` | dry run of the release flow for the base image, publishes nothing | by hand, nightly, and pull requests that change the workflow, `scripts/framework/release/`, `west.yml` or `scripts/ci/` |

`.github/workflows/ci.yml` calls `framework.yml`, and its `ci-gate` job needs it. Every RT1060-EVKB build requires
the verified Zephyr baseline (`-DCRUX_REQUIRE_VERIFIED_ZEPHYR=ON`). A green CI result does not replace
review, and a build in CI is not a run on a board.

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
  `performance` and `portability`; warnings are errors) runs over the 106 sources that the host tests
  build: `scripts/framework/analyze_host.py`, in the `Static analysis` job (`framework-static`). `.clang-tidy` also lists
  `readability-identifier-naming` without options, so it checks no naming rule. The script prints the
  tracked sources that it did not analyse, 60: the sources that the host tests do not build,
  because they need Zephyr or Crux headers or Kconfig values. It does so without failing.
- **clang-tidy on the Zephyr sources.** `scripts/framework/analyze_zephyr.py` (check `static-analysis-zephyr`, `base build` job) runs the same analysis over this repository's sources in the compile database of the application scenario's `native_sim` build: the framework, the fixture application and the scenario. It drops the GCC options that clang refuses; any finding fails.
- **The 60 not analysed by the host analysis.** 16 of those 60 are product sources (`tests/framework/fixture/image/`, `framework/`, `templates/product/app/`), built with
  `-Wall -Wextra -Werror` as `tests/framework/fixture/image/CMakeLists.txt`, `framework/compose/CMakeLists.txt`, `framework/CMakeLists.txt` and
  `templates/product/app/CMakeLists.txt` set. The other 44 are the `native_sim` scenario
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

Known gaps, not scheduled: of the 60 sources above, those of `tests/framework/fixture/image/` and of the scenarios other than the application scenario have no clang-tidy analysis.

The framework's names use the Crux area words `framework` and `app` ([glossary](../glossary.md#framework-and-build-configurations)): its C names start with `crux_framework_` or `crux_app_` and its macros, enumerators and header guards with `CRUX_FRAMEWORK_` or `CRUX_APP_`, and `tests/framework/fixture/image/`, `framework/` and `include/` define no other `crux_` or `CRUX_` name. Its headers are `<crux/framework.h>`, `<crux/app.h>` and `<crux/app_management.h>`, and its CMake alias target is `crux::framework`, a CMake target name and not a C++ namespace.
Its Kconfig symbols are the enabling symbol `CRUX_FRAMEWORK` and the options `CRUX_FRAMEWORK_`; they are the framework's own symbols, not Crux platform symbols of a component.

A Crux test image (`tests/board_images/integration_probe/Kconfig`) defines
`CONFIG_CRUX_INTEGRATION_PROBE`. Crux System refuses a configuration that enables it, as a further
owner of the native watchdog next to `WDT_SHELL`, `HWINFO_SHELL` and `TASK_WDT_HW_FALLBACK`
(`components/system/ports/zephyr/CMakeLists.txt`). The framework never defines that symbol.

## Commits and pull requests

The rules are in CONTRIBUTING.md: [Git workflow](../../CONTRIBUTING.md#git-workflow),
[commit messages](../../CONTRIBUTING.md#commit-messages) and
[pull requests and review](../../CONTRIBUTING.md#pull-requests-and-review). The framework adds the evidence that a
pull request states for the base image ([CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework)).

## Review

A material change gets an independent review, with the verdict `PASS`, `REVISE` or `ESCALATE`, as
[CONTRIBUTING.md](../../CONTRIBUTING.md#pull-requests-and-review) says. The reviewer's checklist is
[reviewing.md](reviewing.md).
