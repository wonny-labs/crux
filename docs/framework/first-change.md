# Your first change

This page takes you from a branch to a pull request with one small change that needs no Zephyr, no container
and no board: a new case in the host tests. You will write the test first, run the checks that run on your
machine, commit it, and read what CI and the reviewer do next. The example change is only there to carry the
steps. You do not need to keep it.

Read the [README](repository-readme.md) and [CONTRIBUTING.md](contributing.md) first if you have not. Words such as
`PASS`, "owner" and "pin" are in the [glossary](../glossary.md).

## 1. What you need

- Git, and a C compiler.
- CMake 3.20 or newer and Ninja.
- Python 3 with PyYAML (CI uses Python 3.12) and clang-format 18.1.8, the version that the format check requires.

[Set up without the Dev Container](native-setup.md#what-you-need-first) lists the tools in more detail. The commands
on this page use no Linux-only tool, except where a step says so. On Windows, use the Dev Container route in
[Getting started](getting-started.md).

## 2. Get the repository and make a branch

Replace `<repository-url>` with the address you were given for this repository. The last argument names the
folder that the commands below use.

```bash
git clone <repository-url> crux
cd crux
git switch -c test/time-sync-range-start
python3 -m venv .venv && . .venv/bin/activate && python -m pip install pyyaml clang-format==18.1.8
```

Name the branch as [CONTRIBUTING.md](contributing.md#commits-and-pull-requests) says.

## 3. Write the test first

The host tests are plain C programs in `tests/framework/host/`. They need no Zephyr. Open `tests/framework/host/test_time_sync_policy.c`.
Each case is a `static void` function that calls `CHECK(...)`, and `main()` calls every case. The function under
test is `crux_framework_time_sync_instant_valid()` of the framework's time synchronisation policy, `framework/src/time_sync_policy.c`;
`framework/src/time_sync_policy.h` says that the supported range starts at `TIME_SYNC_MIN_UNIX_SECONDS`
(946684800, 2000-01-01).

The example case checks that the start of the second before the range is refused. Add it before
`an_sntp_fraction_becomes_nanoseconds_below_a_second_rounding_down()`, and call it from `main()` after
`the_range_check_has_exact_boundaries();`:

```c
static void the_second_before_the_range_is_refused_at_its_start(void)
{
    CHECK(!crux_framework_time_sync_instant_valid(at(INT64_C(946684799), 0u)));
}
```

Now watch the test fail, so that you know it can. The policy already refuses that instant, so this test passes at
once. Make it fail on purpose: delete the `!`, and run the host tests:

```bash
cmake -S tests/framework/host -B build/host -G Ninja -DWORKLOAD_SANITIZE=OFF
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

The `time_sync_policy` test fails, and it prints the failing line and a count:

```text
FAIL <path>/tests/framework/host/test_time_sync_policy.c:<line>: crux_framework_time_sync_instant_valid(at(INT64_C(946684799), 0u))
<n> checks, 1 failures
```

Put the `!` back and run `cmake --build build/host` and `ctest` again. Every test passes and `ctest` ends with
`100% tests passed`.

For new behaviour or a fix you do not need the trick: you write the test for behaviour that the code does not have
yet, it fails, and then you write the code that makes it pass. CONTRIBUTING.md asks for that order and says never to
weaken or delete a test to make a change pass.

## 4. Run the host tests with the sanitizers

CI runs the host tests twice, with the address and undefined-behaviour sanitizers off and on. Use another build
directory for the second run:

```bash
cmake -S tests/framework/host -B build/host-asan -G Ninja -DWORKLOAD_SANITIZE=ON
cmake --build build/host-asan
ctest --test-dir build/host-asan --output-on-failure
```

## 5. Run the other checks that run on your machine

Run these from the repository root, with the virtual environment active:

```bash
python -m unittest discover -s tests/framework/tooling
python scripts/framework/check_boundary.py
python scripts/framework/check_spdx.py
scripts/check-format.sh
```

What each one tells you:

- The tooling tests read the repository's files: scripts, workflows, build files and documents. The run ends with
  `OK`. It also fails when a document drifts from the statement that a test pins, which matters as soon as you
  change a document.
- `check_boundary.py` prints `boundary check passed`. It checks the include rules of the source trees. A test file
  under `tests/framework/host` is outside those trees, but a change to `tests/framework/fixture/image/` or `framework/` is not.
- `check_spdx.py` checks that each first-party C, CMake, Kconfig, Python and shell file starts with the licence
  identifier line. A new file without it fails.
- `check-format.sh` checks that every C file is formatted as `.clang-format` says, with clang-format 18.1.8. It
  prints the number of files it checked. To fix a file, run that clang-format on it.

Three more checks run in CI and need tools that step 1 does not install:

- clang-tidy 18 over the sources that the host tests build, which include the files in `tests/framework/host`:
  `CLANG_TIDY=clang-tidy-18 python3 scripts/framework/analyze_host.py`. Run it on Linux or in the Dev Container.
- Zephyr's checkpatch on the changed C lines, `scripts/check-patch.sh`. It needs a prepared Zephyr checkout in
  `ZEPHYR_BASE`.
- The Zephyr builds and the Twister scenarios. A change to a host test does not touch them, and CI runs them
  anyway.

## 6. Commit

Write the subject as `<type>: <summary>`: a lowercase imperative verb, no final full stop, under 72 characters.
The types in use are `feat`, `fix`, `docs`, `test`, `build`, `ci`, `refactor` and `chore`. Write in English. Say why in
the body when it is not obvious:

```bash
git add tests/framework/host/test_time_sync_policy.c
git commit -m "test: cover the start of the second before the time range" -m "The range check was tested at the last nanosecond before the range, not at the start of that second."
```

## 7. Push and open the pull request

```bash
git push -u origin test/time-sync-range-start
```

Then open a pull request from the branch. Ask the owner for permission to push a branch to this repository.

A pull request description says what changed and why in its opening paragraph. Under `Testing` it says
what was checked and by whom, and what did not run. The revision that each check ran on goes in a pull request comment
([CONTRIBUTING.md](contributing.md#commits-and-pull-requests)). For the example, the title and description are:

```text
test: cover the start of the second before the time range

Adds one case to tests/framework/host/test_time_sync_policy.c: 1999-12-31T23:59:59.000000000Z is out of range.
The host tests checked that second only at its last nanosecond. Issue: <link>

### Testing

Host tests, sanitizers off and on (me): passed.

Not run: clang-tidy and checkpatch on my machine (CI runs them); the change was not run on a board.
```

And the comment:

```text
Host tests, sanitizers off and on, ran at <short SHA>.
```

## 8. What CI runs for the change

The [workflow table in CONTRIBUTING.md](contributing.md#build-and-test) lists the jobs and when they run. For this
change read `Tooling tests`, `Host tests` (sanitizer off and on), `Boundary check`, `Patch style` and `Static
analysis`. A change to `tests/framework/fixture/image/`, `zephyr/`, a configuration fragment, an overlay or `tests/framework` takes its evidence from CI,
and the pull request says so. A build in CI is not a run on a board.

A red job is a result to read, not a check to relax: extend a check rather than loosen it.

## 9. Review and merge

A material change gets an independent review, with the verdicts `PASS`, `REVISE` or `ESCALATE`, and merging needs
the owner's approval: [CONTRIBUTING.md](contributing.md#review) defines both. The checklist that a reviewer
follows is in [reviewing.md](reviewing.md).

## 10. Discard the example

If you did the example only to learn the steps, switch back and delete the branch:

```bash
git switch -
git branch -D test/time-sync-range-start
```

## Next

- To change application code or a build file: [architecture.md](architecture.md) and the "Changing behaviour" section
  of CONTRIBUTING.md. If the check you meet is the boundary check, read [composition-zone.md](composition-zone.md)
  before you look for a way round it. There is none.
- To add a capability: [adding-a-capability.md](adding-a-capability.md).
- To run the Zephyr scenarios on your machine: Part B of the [Tutorial](tutorial.md), or
  [Set up without the Dev Container](native-setup.md#run-the-base-image-scenarios).
