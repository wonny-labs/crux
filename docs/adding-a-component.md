# Adding a component

This guide is for a Crux maintainer who adds a Core component under `components/`. It lists the steps from the
decision to a pull request that is ready for review. To add a service to the framework, use
[Adding a capability](framework/adding-a-capability.md); to add a driver in a product, use
[Writing a product driver](writing-a-product-driver.md).

## Before you start

1. Check [Choosing an API](choosing-an-api.md). Prefer Zephyr's own API or an existing component. Do not add a
   pass-through wrapper of a native API ([AGENTS.md](../AGENTS.md#engineering-approach)).
2. A component adds a public interface. Get the owner's decision before you implement it, with the options and the
   consumer impact ([CONTRIBUTING.md](../CONTRIBUTING.md#making-changes)). [ADR-0001](decisions/0001-application-boundary-and-api-stability.md)
   defines the interface categories and their stability tiers.
3. Register the component's area word in the [naming registry](naming-registry.md#registered-area-words) (ADR-0032
   N2). Its names are then `crux_<name>_`, `CRUX_<NAME>_`, `CONFIG_CRUX_<NAME>` and `crux::<name>`.

## Steps

Write each test before the code that makes it pass ([CONTRIBUTING.md](../CONTRIBUTING.md#making-changes)).

1. **Public header.** Put it in `components/<name>/include/crux/<name>.h`. Document inputs, outputs, errors,
   ownership, lifetime and thread safety with Doxygen comments. Keep native headers out of it
   ([public headers](../CONTRIBUTING.md#public-headers-and-module-dependencies)).
2. **Sources.** Put the portable core and its private port headers in `components/<name>/src/`, and each OS
   provider in `components/<name>/ports/<os>/`. `scripts/check-dependencies.sh` fails a native header or token in
   `components/*/include` and `components/*/src`.
3. **CMake targets.** In `components/<name>/CMakeLists.txt`, define the header target, the core library with
   `-Wall -Wextra -Wpedantic -Werror`, and the usage target `crux::<name>`. Use target-scoped `PUBLIC`, `INTERFACE`
   and `PRIVATE` requirements. `components/reboot/CMakeLists.txt` is a short example.
4. **Host build switch.** Add `<name>` to `_crux_components` in the root `CMakeLists.txt`. This creates the option
   `CRUX_BUILD_<NAME>` and adds `crux::<name>` to the consumer boundary check of
   `cmake/CruxConsumerBoundary.cmake`. If the component needs another component, set its default and its error in
   the same file, as the existing entries do.
5. **Host tests.** Add `tests/<name>/CMakeLists.txt` with one `add_test` per suite, and add the folder to the root
   `CMakeLists.txt` under `CRUX_BUILD_<NAME>`.
6. **Zephyr module.** Add `config CRUX_<NAME>` to `zephyr/Kconfig`: `depends on CRUX_MODULE`, select the Crux
   symbols that it links, and mark it `(Experimental)` in the prompt. In `zephyr/CMakeLists.txt`, add
   `components/<name>/ports/zephyr` under `if(CONFIG_CRUX_<NAME>)`.
7. **Zephyr tests.** Add a Twister test with a `testcase.yaml` for `native_sim/native/64`, for example
   `tests/<name>/zephyr/`, and a script that runs it, following the existing `scripts/test-*.sh`.
8. **CI selection.** Add the component's paths to the `[components]` table of `scripts/ci/checks.toml`, so that the
   fast tier selects its checks. `scripts/` is a protected path: the change needs an approval that covers it
   ([AGENTS.md](../AGENTS.md#protected-paths)).
9. **Documents.** Write the contract page `docs/<name>-contract.md` (a reference page), add a row to
   [component readiness](component-readiness.md) with its evidence and provisional tier, add a row to the
   [capability inventory](architecture.md#current-capability-integration), and link the contract from
   [Use a platform service](README.md#use-a-platform-service).

## Check before the pull request

Run in the Dev Container, from the repository root:

```bash
scripts/check-host.sh
CRUX_HOST_PRESET=host-sanitize scripts/check-host.sh
scripts/check-format.sh
scripts/analyze-host.sh
scripts/check-dependencies.sh
python3 scripts/check_docs.py
```

Then run the component's Zephyr script. The [test guide](../tests/README.md) shows how to run one test while you
work. The pull request lists each check that you or a reviewer ran, with who ran it,
and a pull request comment records the revision
([CONTRIBUTING.md](../CONTRIBUTING.md#pull-requests-and-review)).
