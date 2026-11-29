# Crux Controller

Crux Controller is a controller framework for products built on [Crux](https://github.com/wonny-labs/crux).

Crux is an embedded software platform for Zephyr RTOS firmware.
Crux Controller is for developers who build a networked controller product on Crux.
It is a Zephyr module that a product imports, and its base image runs the framework services with no application.
It uses Crux only through public headers and approved composition interfaces.
It is not a product, not Crux, and it adds no public interface to Crux.
As a downstream integration project, it checks Crux against a real consumer: CI builds it against the pinned Crux, and a daily build of the base image runs against Crux main.

## Table of Contents

- [Capabilities](#capabilities)
- [Status and limits](#status-and-limits)
- [Supported boards](#supported-boards)
- [Quick start](#quick-start)
- [Build a product on Crux](#build-a-product-on-crux)
- [Where to read next](#where-to-read-next)
- [Contributing](#contributing)
- [Licence, support and ownership](#licence-support-and-ownership)

## Capabilities

CI builds two build configurations of `app/`:

- `base`: the controller image with every framework service and no application ([definition](docs/glossary.md#framework-and-build-configurations)).
- `minimal`: a build check of Crux and Zephyr alone, the first build a new board must pass ([definition](docs/glossary.md#framework-and-build-configurations)).

| Capability | Build configuration | Code to read |
|---|---|---|
| The controller framework: its start function composes web management over HTTPS (Crux Access, the web server on the Mbed TLS profile, the status and configuration services and a packaged page), the serial command line with its first-account setup and time synchronisation over SNTP (Simple Network Time Protocol) under health supervision (watchdog, boot counter, safe mode), with the operator commands for the application, reboot, recovery and factory reset behind a login; the base image passes no application | `base` | `framework/src/framework.c`, `framework/src/startup.c`, `framework/src/boot_record.c`, `framework/src/time_sync.c`, `framework/os/supervisor_zephyr.c`, `framework/compose/management_start.c`, `framework/compose/supervision_start.c`, `framework/management/`, `zephyr/`, `include/controller/framework.h` |
| The clock of Crux Time | `minimal` | `app/src/composition.c` |

[Architecture](docs/architecture.md#how-crux-is-consumed) lists each Crux target and header and the file that uses
it, and [Adding a capability](docs/adding-a-capability.md) shows how a service is added to the framework.

## Status and limits

- There is no release.
- No image built from `main` has run on a board.
  The only board record is of an earlier image that `main` does not build ([roadmap](docs/roadmap.md#what-has-run-on-a-board)).
- CI builds `minimal` and `base` for the board and runs the `native_sim` scenarios of the framework in `tests/framework`.
- The `base` image runs with no application: its `main()` passes none.
  The application interface is in the framework, at the lowest stability tier, and a fixture application tests it on `native_sim`.
  No product uses it yet.
- A copy of the [application template](template/README.md) builds and runs on `native_sim` and builds for the board in the nightly checks.
- CI measures static size only.
  Stack use, heap use and timing are not measured.
- It is not evidence for any Crux security claim.
  That evidence is in Crux.

The [roadmap](docs/roadmap.md) gives the details and the reason for each limit.

## Supported boards

| Board | Board target | Probe | Page |
|---|---|---|---|
| NXP RT1060-EVKB Rev B evaluation board (EVKB for short) | `mimxrt1060_evk@B/mimxrt1062/qspi` | SEGGER J-Link | [Board bring-up](docs/board-bring-up.md) |

CI writes the same board target as `mimxrt1060_evk@B//qspi`, with the default SoC left out; Zephyr resolves both to the same target.
[Other boards](docs/board-bring-up.md#other-boards) says what a second board needs.

## Quick start

You do not need a board, and building the board image needs none either.
Supported: x86_64 Linux with Docker Engine, through the Dev Container;
[Set up without the Dev Container](docs/native-setup.md) is the alternative on Ubuntu 24.04.

1. Clone the repository and open it in the Dev Container, as [Getting started](docs/getting-started.md#set-up-the-dev-container) describes.
   Use **Dev Containers: Reopen in Container** in VS Code, or `bash scripts/dev-shell.sh` on the command line.
2. The first run sets up the workspace, Zephyr and the Zephyr SDK by itself, which downloads several gibibytes (GiB).
   It is done when it prints `setup: workspace <folder>, Zephyr SDK <version>, West version: <version>`; in VS Code, each attach prints `bootstrap: workspace   ok` and `bootstrap: Zephyr SDK  ok`.
   If it stops with `setup: failed during <step>`, fix the cause and run the same command again; [Getting started](docs/getting-started.md#set-up-the-dev-container) has the details.
3. Follow the [Tutorial](docs/tutorial.md): the host tests, one run of the `native_sim` scenarios of the base image with Twister (Zephyr's test runner) and one build of the base image for the EVKB.

Look a failure up by its message in [troubleshooting](docs/troubleshooting.md).

## Build a product on Crux

A product is a firmware repository outside this one.
It imports Crux and this module, and adds its own application.
Start it from the [application template](template/README.md), a folder that a product team copies once.
[`tests/product_integration/west.yml`](tests/product_integration/west.yml) is the manifest of a fixture product that imports this repository in that way, and `run.sh` in the same folder builds and runs it on `native_sim`.
Read the Crux guides at the revision that `west.yml` pins:

- [Choosing an API](https://github.com/wonny-labs/crux/blob/7bdd6e2bd2840080085e0de0f4fb8e10fa1b2cf9/docs/choosing-an-api.md)
- [Composition interfaces](https://github.com/wonny-labs/crux/blob/7bdd6e2bd2840080085e0de0f4fb8e10fa1b2cf9/docs/composition-interfaces.md)
- [Product Composition Guide](https://github.com/wonny-labs/crux/blob/7bdd6e2bd2840080085e0de0f4fb8e10fa1b2cf9/docs/product-composition.md), with its [product template](https://github.com/wonny-labs/crux/blob/7bdd6e2bd2840080085e0de0f4fb8e10fa1b2cf9/templates/product/README.md)
- [Component readiness](https://github.com/wonny-labs/crux/blob/7bdd6e2bd2840080085e0de0f4fb8e10fa1b2cf9/docs/component-readiness.md)

## Where to read next

| You want to | Read |
|---|---|
| Understand the source trees, the zones, the threads and how Crux is consumed | [Architecture](docs/architecture.md), with the [glossary](docs/glossary.md) |
| Know what is built and what has run on a board | [Roadmap](docs/roadmap.md) |
| Start a product repository on the framework | [Application template](template/README.md), with the [controller framework](docs/design/controller-framework.md) page |
| Make a first change, from a branch to a pull request | [First change](docs/first-change.md), then [CONTRIBUTING.md](CONTRIBUTING.md) |
| Add a capability | [Adding a capability](docs/adding-a-capability.md) and [the composition zone](docs/composition-zone.md) |
| Review a change | [Reviewing](docs/reviewing.md) |
| Run an image on a board, with the authorisation that the board page requires | [Board bring-up](docs/board-bring-up.md) |
| Find any other page by task | [Documentation map](docs/README.md) |

## Contributing

Ask a question or report a problem as an issue at <https://github.com/wonny-labs/crux-controller/issues>.
Changes come as pull requests, under the rules of [CONTRIBUTING.md](CONTRIBUTING.md); [CHANGELOG.md](CHANGELOG.md) records each change.

## Licence, support and ownership

- Licence: Apache-2.0. See `LICENSE`.
- Ownership: the repository owner, the account in `CODEOWNERS` ([glossary](docs/glossary.md#people-and-board-procedures)).
- Support and private security reports: `SECURITY.md`.
- Releases: `RELEASE.md`.
