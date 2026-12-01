# Crux Controller

Crux Controller is a controller framework for building devices on [Crux](https://github.com/wonny-labs/crux), a reusable embedded software platform.

- **Framework:** common controller services your application builds on: web management over HTTPS, serial command line, time synchronisation, health supervision.
- **Starter template:** the [application template](templates/framework-product/README.md), the starting point of a product repository, copied once.

It runs on Zephyr today, as a Zephyr module.
It is for developers of device products.
It is in development and is not a finished product.
There is no release.
On a board, only boot log lines of the `base` image across resets are recorded ([Status and limits](#status-and-limits)).
To try it without a board, follow the [Quick start](#quick-start), which uses the [Tutorial](docs/framework/tutorial.md).

## Table of Contents

- [What it provides](#what-it-provides)
- [Quick start](#quick-start)
- [Status and limits](#status-and-limits)
- [Supported boards](#supported-boards)
- [Build a product on Crux](#build-a-product-on-crux)
- [Where to read next](#where-to-read-next)
- [Contributing](#contributing)
- [Licence, support and ownership](#licence-support-and-ownership)

## What it provides

- **Startup:** one start function, `crux_fwk_start()`, starts the services in a defined order, and a Kconfig switch leaves a service out.
- **Web management over HTTPS:** status and parameters, with a packaged web page.
- **Serial command line:** first-account setup, and operator commands such as reboot, recovery and factory reset behind a login.
- **Time synchronisation:** sets the Crux Time clock over SNTP (Simple Network Time Protocol).
- **Health supervision:** watchdog, boot counter and safe mode.

[Services of the base image](docs/framework/capabilities.md) gives their policy, settings and limits, the build configurations and the code to read.

## Quick start

You do not need a board, and building the board image needs none either.
Supported: x86_64 Linux with Docker Engine, through the Dev Container;
[Set up without the Dev Container](docs/framework/native-setup.md) is the alternative on Ubuntu 24.04.

1. Clone the repository and open it in the Dev Container, as [Getting started](docs/framework/getting-started.md#set-up-the-dev-container) describes.
   Use **Dev Containers: Reopen in Container** in VS Code, or `bash scripts/framework/dev-shell.sh` on the command line.
2. The first run sets up the workspace, Zephyr and the Zephyr SDK by itself, which downloads several gibibytes (GiB).
   It is done when it prints `setup: workspace <folder>, Zephyr SDK <version>, West version: <version>`; in VS Code, each attach prints `bootstrap: workspace   ok` and `bootstrap: Zephyr SDK  ok`.
   If it stops with `setup: failed during <step>`, fix the cause and run the same command again; [Getting started](docs/framework/getting-started.md#set-up-the-dev-container) has the details.
3. Follow the [Tutorial](docs/framework/tutorial.md): the host tests, one run of the `native_sim` scenarios of the base image with Twister (Zephyr's test runner) and one build of the base image for the NXP RT1060 evaluation board (EVKB).

Look a failure up by its message in [troubleshooting](docs/framework/troubleshooting.md).

## Status and limits

- The GitHub Actions workflows in `.github/workflows` build the [build configurations](docs/framework/capabilities.md#build-configurations) `minimal` and `base` for the board, run the framework's `native_sim` scenarios and measure static size only, not stack use, heap use or timing. The results are the checks of each commit; this page claims none. No run of the Jenkins pipeline in `Jenkinsfile` on a Jenkins server is recorded.
- The application interface is at the lowest stability tier, and no product uses it yet.
- It is not evidence for any Crux security claim; that evidence is in Crux.

The [roadmap](docs/framework/roadmap.md) says what is built, what has run on a board and why each limit stands.

## Supported boards

| Board | Board target | Probe | Page |
|---|---|---|---|
| NXP RT1060-EVKB Rev B evaluation board (EVKB for short) | `mimxrt1060_evk@B/mimxrt1062/qspi` | SEGGER J-Link | [Board bring-up](docs/framework/board-bring-up.md) |

CI writes the same board target as `mimxrt1060_evk@B//qspi`, with the default SoC left out; Zephyr resolves both to the same target.
[Other boards](docs/framework/board-bring-up.md#other-boards) says what a second board needs.

## Build a product on Crux

A product is a firmware repository outside this one.
It imports Crux and this module, and adds its own application.
Start it from the [application template](templates/framework-product/README.md), a folder that a product team copies once.
[`tests/framework/product_integration/west.yml`](tests/framework/product_integration/west.yml) is the manifest of a fixture product that imports this repository in that way, and `run.sh` in the same folder builds and runs it on `native_sim`.
Read the Crux guides at the revision that `west.yml` pins:

- [Choosing an API](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/choosing-an-api.md)
- [Composition interfaces](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/composition-interfaces.md)
- [Product Composition Guide](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/product-composition.md), with its [product template](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/templates/product/README.md)
- [Component readiness](https://github.com/wonny-labs/crux/blob/bf9a0bb1fbc0b8cec48e311fc2dedff40096ba1d/docs/component-readiness.md)

## Where to read next

| You want to | Read |
|---|---|
| Understand the source trees, the zones, the threads and how Crux is consumed | [Architecture](docs/framework/architecture.md), with the [glossary](docs/framework/glossary.md) |
| Know what is built and what has run on a board | [Roadmap](docs/framework/roadmap.md) |
| Start a product repository on the framework | [Application template](templates/framework-product/README.md), with the [controller framework](docs/framework/design/controller-framework.md) page |
| Make a first change, from a branch to a pull request | [First change](docs/framework/first-change.md), then [CONTRIBUTING.md](CONTRIBUTING.md) |
| Add a capability | [Adding a capability](docs/framework/adding-a-capability.md) and [the composition zone](docs/framework/composition-zone.md) |
| Review a change | [Reviewing](docs/framework/reviewing.md) |
| Run an image on a board, with the authorisation that the board page requires | [Board bring-up](docs/framework/board-bring-up.md) |
| Find any other page by task | [Documentation map](docs/framework/README.md) |

## Contributing

Ask a question or report a problem as an issue at <https://github.com/wonny-labs/crux-controller/issues>.
Changes come as pull requests, under the rules of [CONTRIBUTING.md](CONTRIBUTING.md); [CHANGELOG.md](CHANGELOG.md) records each change.

## Licence, support and ownership

- Licence: Apache-2.0. See `LICENSE`.
- Ownership: the repository owner, the account in `CODEOWNERS` ([glossary](docs/framework/glossary.md#people-and-board-procedures)).
- Support and private security reports: `SECURITY.md`.
- Releases: `RELEASE.md`.
