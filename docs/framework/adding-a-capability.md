# Adding a capability

This is a recipe for adding a *capability* to the framework: a service of the Zephyr module that the base
image runs and that a product can leave out with its Kconfig switch. It is worked through with time synchronisation
(`CRUX_FRAMEWORK_TIME_SYNC`: an SNTP query that sets the Crux Time realtime clock), because it touches
every part: a switch, a portable policy with a host test, glue, an adapter, a startup step, a scenario and the checks
of the base image. Every file named here exists on `main`. Read the [architecture](architecture.md) and the
[glossary](../glossary.md) first if the terms are new, and [CONTRIBUTING.md](../../CONTRIBUTING.md) for the rules that apply
to every change.

Ground rules that shape the order of work:

- **Tests first.** Write the test, watch it fail, then write the code. CONTRIBUTING.md asks for this
  for new behaviour and for fixes, and says that an existing test or check is never weakened or deleted
  to make a change pass.
- **CI is the reference.** Zephyr builds, Twister runs and the budget numbers that a pull request cites come
  from CI. The [Tutorial](tutorial.md) and [Set up without the Dev Container](native-setup.md) give the CI commands for a
  local `native_sim` run, and
  a local result does not replace CI. You can also run the tooling tests, the boundary check and the host
  tests locally.
- **Public means only.** A capability uses public Crux headers and targets. If it seems to need a Zephyr header
  or a Crux private header in `framework/src`, stop: that is either a new zone entry (a separate reviewed pull
  request) or a *finding*. Section 5 says what the rule is for drivers.
- **A build is not a release and not a board run.** A green CI build does not mean the image ran on a board,
  and the pull request must not say so. Merging needs the owner's approval (see [the owner](../glossary.md#people-and-board-procedures)); a green CI and a
  review `PASS` do not give it.

## 1. Decide the shape

Answer these before writing any file. The answers of time synchronisation are in brackets.

1. Which Crux component does the capability use, through which public header and target? (Crux Time:
   `<crux/time.h>` and the Time authority `<crux/time_authority.h>`, both from `crux::time`.)
2. Does the portable core need anything that `framework/src` may not include? If the answer is a Zephyr header, it
   goes into the adapter zone `framework/ports/zephyr` behind a port header; a composition interface or a provider name goes
   into the composition zone `framework/compose`. (Yes: the Zephyr SNTP library, `zephyr/net/sntp.h`, which is on the
   allow-list of `framework/ports/zephyr`. The port is `framework/src/time_sync_port.h`.)
3. What Kconfig and Zephyr symbols does the service need, and is it on by default? A switch
   `CRUX_FRAMEWORK_<NAME>` in `framework/Kconfig` depends on them and is `default y`, so it is on whenever they
   are; a product leaves it out by turning it off. (`depends on SNTP && NET_UDP && NET_IPV4`; its settings
   `CRUX_FRAMEWORK_TIME_*` depend on the switch.)
4. Which Crux pieces does the base image have to provide, as Kconfig and devicetree? They go into
   `tests/framework/fixture/image/conf/base.conf` or a board file. (`CONFIG_SNTP=y` and the network of `boards/net.overlay`.)
5. Is there logic that can be plain C? Put it in its own file in `framework/src` so that a host test can run it.
   (The decision what an answer may do to the clock: `framework/src/time_sync_policy.[ch]`.)
6. Where does it start, and what happens when it fails? Startup is a table of steps
   (`framework/src/startup.c`); a failure of a service step is logged and the device runs without it. (Its own
   step after the command line; left out in safe mode; an alarm for a hang of its thread.)

## 2. The order of work

Work in the order of this table. Each row is a small commit with its test first.

| # | What | Files (time synchronisation) | Test written first | What CI does with it |
|---|---|---|---|---|
| 1 | Limits and budget | none: the `base` row of `tests/framework/fixture/image/budgets/limits.json` covers the image | none | `Budget base` job: `scripts/framework/budgets/check.py` compares the image with the row |
| 2 | Plain-C policy | `framework/src/time_sync_policy.[ch]`, `tests/framework/host/CMakeLists.txt` | `tests/framework/host/test_time_sync_policy.c` | `Host tests` job, with the sanitizers off and on, and the coverage gate |
| 3 | Switch, glue, port, adapter, build, startup step | `framework/Kconfig`, `framework/src/time_sync.[ch]`, `framework/src/time_sync_port.h`, `framework/ports/zephyr/time_sync_zephyr.c`, `framework/CMakeLists.txt`, `framework/src/startup.c` and `framework/src/framework.c` | the tooling tests that read the switch, the build file and the sources (`tests/framework/tooling/test_sntp.py`) | `Tooling tests`; `Boundary check`; the `base` job |
| 4 | Scenario on `native_sim` | `tests/framework/time_sync/` (`CMakeLists.txt`, `prj.conf`, `app.overlay`, `testcase.yaml`, `src/test_time_sync.c`) | the scenario itself | The `base` job runs `west twister -p native_sim/native/64 -T crux/tests/framework`, which runs every scenario |
| 5 | Image checks | `tests/framework/fixture/image/conf/base.conf`, `scripts/ci/checks.toml` (the checks `base-config` and `base-symbols`, and the `REQUIRE` value of the job `framework-budget-base`) | `tests/framework/tooling/test_ci_tiers.py` and the tooling tests of the checks | The `base` and `Budget base` jobs |
| 6 | Documents | [capabilities.md](capabilities.md), [architecture.md](architecture.md), `README.md`, `docs/framework/roadmap.md`, the specification and, if Crux taught something, the pull request | the document tests of `tests/framework/tooling` | `Tooling tests` |

The tooling tests are ordinary `unittest` files that read the repository's files as text (Kconfig, CMake,
`.conf`, the workflows, the documents). That is what lets a capability be written test-first without a Zephyr build.

### 2.1 Limits and budget

The base image has one row in `tests/framework/fixture/image/budgets/limits.json`, with the confirmed margin of 25 percent free in every region.
A capability changes the size of the image, and the `Budget base` job measures it. Do not change a limit in the
same pull request to make a build pass: the file's own comment says a change to it is a reviewed change. A new image
needs its row first, in its own commit, because `scripts/framework/budgets/check.py` fails a configuration that has no row.

The job also compares the image with `tests/framework/fixture/image/budgets/baseline.json` and warns when:

- a region or report total grows by 2 percent or more of its baseline value;
- a region that had 0 bytes in the baseline starts to be used;
- a measured region or report total, or the whole configuration, has no baseline value;
- a baseline value names a region that the job did not measure.

A warning does not fail the job. If the change is intended, replace the
`base` entry of the baseline with the entry that the job prints, in the same pull request, and say why in its description.

### 2.2 The policy as plain C

`framework/src/time_sync_policy.c` includes ISO C only and names no Crux or Zephyr symbol, so
`tests/framework/host/CMakeLists.txt` builds it on the host with `-Wall -Wextra -Wpedantic -Werror`. Write the host test
`tests/framework/host/test_time_sync_policy.c` first. It fails to build without the policy. Run it with and
without the sanitizers, as CI does:

```bash
cmake -S tests/framework/host -B build/host -G Ninja -DWORKLOAD_SANITIZE=ON
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

Use `-DWORKLOAD_SANITIZE=OFF` for the other half. The `coverage-host` job of CI builds the host tests with
coverage, and its check `coverage-host-gate` fails below the [coverage gate](../../tests/suites.md#test-coverage), so a policy without tests lowers the total. Skip this part if
the capability has no logic of its own.

### 2.3 Switch, glue, port, adapter, build, startup step

- **Kconfig.** A `config CRUX_FRAMEWORK_TIME_SYNC` block inside `if CRUX_FRAMEWORK` in
  `framework/Kconfig`, `default y`, depending on the Zephyr symbols it needs and selecting nothing. Its settings depend
  on the switch. The fragment `tests/framework/fixture/image/conf/base.conf`, not the switch, turns the Crux and Zephyr symbols on.
- **Glue.** `framework/src/time_sync.[ch]` is the one place that calls the Crux Time authority. The core includes
  public headers only (`<crux/time.h>`, `<crux/time_authority.h>`, `<crux/logging.h>`).
- **Port and adapter.** `framework/src/time_sync_port.h` declares the thread start, the sleep and the query in ISO C;
  `framework/ports/zephyr/time_sync_zephyr.c` implements them with `zephyr/kernel.h` and `zephyr/net/sntp.h`.
- **Build.** In `framework/CMakeLists.txt`, inside `if(CONFIG_CRUX_FRAMEWORK)`:

  ```cmake
  if(CONFIG_CRUX_FRAMEWORK_TIME_SYNC)
      zephyr_library_sources(
          "${crux_framework_root}/framework/src/time_sync.c"
          "${crux_framework_root}/framework/src/time_sync_policy.c"
          "${crux_framework_root}/framework/ports/zephyr/time_sync_zephyr.c")
  endif()
  ```

  No `target_include_directories` beyond the one interface path of `include/`: the boundary check reads includes and
  cannot see CMake include paths, so `tests/framework/tooling` checks that none is added.
- **Startup step.** The step table of `framework/src/startup.c` and the start function in `framework/src/framework.c`
  run the step, log its name and result, and go on without the service when it fails. A start prerequisite on a
  service that the build leaves out fails the build with a clear message (`framework/CMakeLists.txt`), and the check
  `base-prerequisite-refused` shows it.
- **Supervision.** A framework thread gets a task watchdog channel, or an alarm (`framework/src/service_alarm.h`) when
  the device can do its work without it, and the count of channels is checked at build
  time (`TASK_WDT_CHANNELS` in `framework/Kconfig`).

Then run the checks that do not need Zephyr:

```bash
python -m unittest discover -s tests/framework/tooling -v
python scripts/framework/check_boundary.py
```

`scripts/framework/check_boundary.py` with `--crux-root <a Crux checkout>` is the stronger form
that CI runs: it also requires every `<crux/NAME.h>` to be a header Crux publishes. If the boundary
check fails, do not look for an exception. There is none; read
[composition-zone.md](composition-zone.md).

### 2.4 The scenario

`tests/framework/time_sync/` is a Zephyr application with a `testcase.yaml` for Twister. It builds the framework from
the module, through its start function as a product does, and answers the SNTP queries from a UDP responder on the
loopback interface. Write down what the scenario cannot show: it runs on `native_sim`, with no board clock, no network
delay and no real server. State that limit in the test source's header comment.

A local Twister run (step 5 of the [Tutorial](tutorial.md#5-one-native_sim-run)) is optional. The `base` job's result
is the one the pull request cites; say in the pull request whether the scenario ran locally before CI.

### 2.5 The image checks

The checks of the `framework-base` job in `scripts/ci/checks.toml` read what the board build resolved, because an unmet Kconfig
dependency only prints a warning: the image would build without the capability.

1. `base-config` checks the resolved `.config` and `zephyr.dts`: add the options that must be on (the switch and the
   Crux and Zephyr symbols) and, if the capability excludes something, the options that must be off.
2. `base-symbols` checks with `nm` that the glue and the Crux calls it makes are linked; add the new functions.
3. The job `framework-budget-base` names, in its `REQUIRE` value, the symbols that the `Budget base` build must have resolved;
   add the switch.

The nightly build against Crux `main` and the Dev Container job run the same `base-config` commands, and a tooling test
compares them. A new check id goes into `EXPECTED_FULL` in `tests/framework/tooling/test_ci_tiers.py`. No job flashes, resets or
runs anything on a board, and the `Budget` job uploads nothing: the framework publishes hashes only, and a test fails
if a framework workflow (`framework-*.yml`) uploads an artefact.

### 2.6 The documents

- **[capabilities.md](capabilities.md)**: a section with what the service does, its policy and settings, and its
  limits, and the service in the [build configurations table](capabilities.md#build-configurations) with the code to read.
- **[architecture.md](architecture.md)**: the startup step in the startup table, the thread in the thread table, and the Crux piece in the
  table of Crux pieces.
- **`README.md`**: a new service in its "What it provides" list.
- **`docs/framework/roadmap.md`**: the status of the service, with `not run` on a board until a board record
  shows a board run.
- **The specification** (`docs/framework/design/framework-spec.md`): the requirement or criterion the service meets.
- **What using Crux taught**, when it taught something: in a pull request comment, label each statement Measured (you ran it
  and name the command), Inferred (read from Crux source, not run) or Open. Results that only CI can produce are written
  as Open with the CI job named, and recorded once CI has run, with the revision and the label Recorded.
- **The pull request**: a breaking change to a public interface carries a `BREAKING CHANGE:` footer; release notes per tag replace a change log ([CONTRIBUTING.md](../../CONTRIBUTING.md#versions-and-releases)).
- **[Framework checks](contributing.md)**: its static analysis section states how many sources the host tests build and how many sources
  clang-tidy does not analyse, and `tests/framework/tooling/test_contributing_standard.py` checks those counts against the
  repository. A capability that adds C sources changes them.

## 3. Checks before the pull request, and what to write in it

Run the tooling tests and the boundary check locally, and the host tests if you have CMake and a C
compiler. List under `Testing` in the pull request each check that you or a reviewer ran, with who ran it and its
result, and name what was not run; record the revision that each check ran on in a pull request comment
([CONTRIBUTING.md](../../CONTRIBUTING.md#pull-requests-and-review)). The `Not run:` list ends with: Zephyr builds, Twister scenarios and
the Budget numbers come from CI (a local Twister run is optional); nothing ran on a board. Two cautions:

- A local compile with the host compiler is necessary and not sufficient. Once, GCC in CI rejected a
  comparison between constants of two different anonymous enums (`-Werror=enum-compare`) that the local Apple clang
  accepted.
- The Crux behaviour you rely on is read from the source. Say so in the pull request (Inferred),
  name the file, and do not assume a later Crux revision behaves the same.

If the capability needs a change in a Crux component, make it in that component, under the component's own interface
decision ([ADR-0032](../decisions/0032-one-repository-for-crux-and-its-framework.md)).

## 4. Mechanical check list

Use this at the end. `<NAME>` is the name of the service, short and in capitals.

- [ ] `framework/Kconfig` has `CRUX_FRAMEWORK_<NAME>` inside `if CRUX_FRAMEWORK`, `default y`,
      depending on what it needs and selecting nothing.
- [ ] `framework/CMakeLists.txt` adds the sources inside the condition of the switch and no include path.
- [ ] The portable logic is in `framework/src` with a host test in `tests/framework/host`; Zephyr calls are in `framework/ports/zephyr`,
      composition calls in `framework/compose`, behind port headers.
- [ ] The startup step logs its result and the device runs without the service when it fails.
- [ ] `tests/framework/fixture/image/conf/base.conf` (or a board file) turns on what the service needs, with comments naming the Crux revision
      they were read at.
- [ ] `tests/framework/<name>/` has a `testcase.yaml` with `platform_allow` and `integration_platforms` set to
      `native_sim/native/64`.
- [ ] `base-config`, `base-symbols` and the `REQUIRE` value of `framework-budget-base` in `scripts/ci/checks.toml` name the
      service; new check ids are in `EXPECTED_FULL`.
- [ ] Every new first-party C, CMake, Kconfig, Python and shell file starts with
      `SPDX-License-Identifier: Apache-2.0` in the form of section 4.1, and `python scripts/framework/check_spdx.py` passes.
- [ ] `scripts/check-format.sh` passes, with clang-format 18.1.8.
- [ ] `CLANG_TIDY=clang-tidy-18 python3 scripts/framework/analyze_host.py` passes. A new plain-C source that the host tests
      build is analysed. A new source that needs Zephyr or Crux headers shows up in the list of sources that are not
      analysed, without failing, and the counts in [framework checks](contributing.md#static-analysis-and-coding-standard) change.
- [ ] `scripts/check-patch.sh` (the `Patch style` job: Zephyr's checkpatch, rule BRACES, on the changed C lines)
      passes. It needs a prepared Zephyr checkout in `ZEPHYR_BASE`, so CI is the practical place to run it.
- [ ] The documents of section 2.6 are updated.
- [ ] `python -m unittest discover -s tests/framework/tooling` and `python scripts/framework/check_boundary.py` pass.
- [ ] The pull request lists under `Testing` each check that you or a reviewer ran, with who ran it, a pull request
  comment records the revision, and the description says that CI builds are not board runs.

### 4.1 The licence line

`scripts/framework/check_spdx.py` runs in the `Tooling tests` job (the workflow step `Check SPDX headers`). It requires an exact line
at the top of each covered file. Put it on the first line, or on the second line when the first is a shebang:

| Files | The line |
|---|---|
| `.c` and `.h` | `/* SPDX-License-Identifier: Apache-2.0 */` |
| `CMakeLists.txt`, `Kconfig`, `.cmake`, `.py` and `.sh` | `# SPDX-License-Identifier: Apache-2.0` |

`.conf` files, devicetree overlays, documents, JSON, YAML and the web assets of the management page are not covered.
The script keeps a list of one older script that lacks the line, and an entry that no longer applies is an error, so the
list can only get shorter. Do not add to it.

### 4.2 Format, static analysis and patch style

These three checks run in CI and, for the first two, on your machine
([framework checks](contributing.md#static-analysis-and-coding-standard) has the scope of each):

- `scripts/check-format.sh` fails when a tracked C file differs from what clang-format 18.1.8 produces with
  `.clang-format`. It needs that exact version.
- `scripts/framework/analyze_host.py` runs clang-tidy 18 over the sources that the host tests build and lists the tracked
  sources that it did not analyse. Any finding fails the job.
- `scripts/check-patch.sh` runs Zephyr's checkpatch with the rule BRACES on the C lines that the change adds.

## 5. Drivers and HAL: what the rule is and where the reasoning lives

A capability may seem to need a driver or a hardware abstraction layer (HAL). This section says what the repository
records and where to read more. It adds no policy.

**The rule.** `tests/framework/fixture/image/src` and `framework/src` include no Zephyr header. `framework/ports/zephyr` and `framework/compose` include
only the Zephyr headers on their exact allow-lists. Driver headers (`zephyr/drivers/*`), vendor headers (`fsl_*.h`) and every
other header that is not on a list fail the boundary check, and there is no exception, waiver or per-file opt-out
([CONTRIBUTING.md](../../CONTRIBUTING.md#the-framework)).

**The reason given in the repository.** A boundary that a change can step over says nothing about what a real
consumer can use, and it would hide the gap that this repository exists to find (CONTRIBUTING.md, "The framework", and
[framework checks, "The boundary"](contributing.md#the-boundary)).
[composition-zone.md](composition-zone.md#the-allow-list-of-zephyr-headers) lists the Zephyr headers that are left
off on purpose, each with its reason. For drivers it says that a driver or network detail in the composition zone
"would be a second product layer, not a composition".

**How a capability reaches a device.** No source of this repository includes a driver header, and the boundary check
would fail one. Health supervision names the devicetree alias `crux-watchdog0` and Kconfig options, and Crux System
calls the watchdog and HWINFO drivers inside its own binding.
The framework's own Zephyr use is the kernel, the SNTP library and the supervision headers in the adapter zone and the
file system in the composition zone, behind port headers that the core declares
([architecture.md](architecture.md#layers-and-zones)).

**No layer of its own.** CONTRIBUTING.md, "Making changes", says to reuse suitable native Zephyr facilities and
existing components rather than introducing speculative abstraction layers. A port header covers one service for one zone. It is not a general hardware
layer, and the repository does not have one.

**Out of scope.** The roadmap records GPIO, I2C and SPI as out of scope, with direct use of Crux Thread, Sync, Queue
and Serial (Crux has no Queue), and any firmware image in public form ([roadmap.md](roadmap.md#what-is-not-yet-possible-and-why)).
These are recorded positions, not commitments. A capability that needs one of them is a scope question: put the need and the
alternatives in the pull request. CONTRIBUTING.md does not rule on it. A new Zephyr header in a zone is a reviewed
change of `scripts/framework/check_boundary.py`, `tests/framework/tooling/test_boundary.py` and `docs/framework/composition-zone.md` together.

**Where the reasoning lives.**

- In this repository: [composition-zone.md](composition-zone.md) ("Why a zone", "The adapter zone"),
  [architecture.md](architecture.md) ("Why zones exist").
- In the Crux documents:
  [`docs/choosing-an-api.md`](../choosing-an-api.md)
  asks three questions in order (an OS or hardware facility, a platform service that Crux provides, the product's own
  behaviour) and sends each kind of code to a place, and
  [`docs/composition-interfaces.md`](../composition-interfaces.md)
  describes the two routes to Zephyr for a product. That guidance is general. The Zephyr headers that this
  repository allows are the lists of its own boundary check.

## Files that need a reviewed change

This is a reading aid, collected from [CONTRIBUTING.md](../../CONTRIBUTING.md), the protected paths of
[AGENTS.md](../../AGENTS.md#protected-paths) and comments in the files. Those two files are the authority; where
this list and they differ, follow them. CONTRIBUTING asks for an independent review of a material change, and
asks for the three boundary files to change together.

- `scripts/framework/check_boundary.py`, `tests/framework/tooling/test_boundary.py` and `docs/framework/composition-zone.md`: change together
  in one reviewed pull request (CONTRIBUTING, "The framework").
- `tests/framework/fixture/image/CMakeLists.txt`, `framework/management/management.cmake` and `framework/management/entropy.cmake`: they may add
  no include path, and a tooling test reads them for that (CONTRIBUTING, "The framework"). `framework/CMakeLists.txt` adds
  `framework/include/` to the interface target, and `framework/test/include/` only for fault injection.
- `scripts/ci/west-framework.yml` and `tests/framework/tooling/test_manifest.py`: the workspace manifest of the
  framework's CI (CONTRIBUTING, "The framework", and [framework checks](contributing.md#the-workspace-manifest)); `docs/framework/dependencies.md` lists its projects.
- `tests/framework/fixture/image/budgets/limits.json`: its own `_comment` says that a change there is a reviewed change; CONTRIBUTING says a
  limit is not changed in the same pull request to make a change pass.
- `scripts/ci/` (the CI map file `checks.toml` and its scripts), `.gitleaksignore` (the reviewed false positives of the secret scan), `.github/workflows/*.yml`, `Jenkinsfile`, `scripts/framework/check_mbed_only.py`, `scripts/framework/build-board.sh`, `scripts/framework/budgets/` (the size budget scripts; see the [source map](contributing.md#source-map)): the files under `scripts/` and `.github/` and the `Jenkinsfile` are protected paths of AGENTS.md, and
  `.gitleaksignore` is not. All of them hold the checks or the licence gate of the Mbed TLS group, and a
  reviewer should look at a change to them.
- `CONTRIBUTING.md` itself.
